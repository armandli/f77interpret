#include <vm.h>

#include <cstring>

#include <algorithm>
#include <new>

#include <arith.h>
#include <parser_util.h>
#include <typing.h>

// Array expressions: loops over the elements of arrays, and the temporary
// arrays that take their values (ADR-059).

namespace f77i {

// The compiler has checked ranks, and bounds that are constant.
void VM::check_shapes(
    const s::uint32_t* ip,
    s::uint32_t a,
    s::uint32_t b) const
{
  const Array& left = mArrays[a];
  const Array& right = mArrays[b];
  for (s::uint32_t i = 0; i < left.rank; ++i) {
    s::uint64_t m = left.dims[i].declared();
    s::uint64_t n = right.dims[i].declared();
    if (m == n) continue;
    fail(ip, different_shapes(mChunk.arrays[a], mChunk.arrays[b], i, m, n));
  }
}

void VM::fill_array(const s::uint32_t* ip) const {
  const Array& array = mArrays[ip[0]];
  const unsigned char* value = mStorage.get() + ip[1];
  if (array.text) value = bytes_at(load_as<Slot>(value));
  if (array.strided) {
    constexpr ArrayDim NO_STEPS[MAX_RANK] = {};
    return move_elements(Layout{array.address, array.dims},
                         Layout{reinterpret_cast<s::uintptr_t>(value),
                                NO_STEPS},
                         array.dims, array.rank, array.size);
  }
  Slot data[2];
  put_array(ip, ip[0], data);
  auto bytes = static_cast<s::size_t>(array.count * array.size);
  if (bytes == 0) return;
  unsigned char* to = bytes_at(data[0]);
  s::memcpy(to, value, array.size);
  // the elements that have it are copied to as many after them
  for (s::size_t done = array.size; done < bytes; done *= 2)
    s::memcpy(to + done, to, s::min(done, bytes - done));
}

void VM::copy_array(const s::uint32_t* ip) {
  const Array& target = mArrays[ip[0]];
  const Array& source = mArrays[ip[1]];
  if (not target.strided and not source.strided) {
    Slot to[2];
    Slot from[2];
    put_array(ip, ip[0], to);
    put_array(ip, ip[1], from);
    check_shapes(ip, ip[0], ip[1]);
    s::memmove(bytes_at(to[0]), bytes_at(from[0]),
               static_cast<s::size_t>(to[1] * target.size));
    return;
  }
  Layout to = layout(ip, ip[0]);
  Layout from = layout(ip, ip[1]);
  check_shapes(ip, ip[0], ip[1]);
  if (target.count == 0) return;
  if (not may_store(ip[0], ip[1])) {
    char* copy = temp_array(ip, source.count * source.size);
    Layout dense = dense_layout(source,
                                reinterpret_cast<s::uintptr_t>(copy));
    move_elements(dense, from, source.dims, source.rank, source.size);
    from = dense;
  }
  move_elements(to, from, target.dims, target.rank, target.size);
}

Layout VM::layout(const s::uint32_t* ip, s::uint32_t index) const {
  const Array& array = mArrays[index];
  if (not array.strided) {
    Slot data[2];
    put_array(ip, index, data);
  }
  return Layout{array.address, array.dims};
}

bool VM::may_store(s::uint32_t to, s::uint32_t from) const {
  const Array& target = mArrays[to];
  const Array& source = mArrays[from];
  return stores_apart(Layout{target.address, target.dims}, target.size,
                      Layout{source.address, source.dims}, source.size,
                      target.dims, target.rank);
}

Layout VM::dense_layout(const Array& array, Slot address) {
  s::uint64_t stride = array.size;
  for (s::uint32_t i = 0; i < array.rank; ++i) {
    mDense[i].stride = stride;
    stride *= array.dims[i].declared();
  }
  return Layout{address, mDense.data()};
}

// Copies elements that lie one after the other from the address from on to
// their places.
void VM::scatter(s::uint32_t index, Slot from) {
  const Array& array = mArrays[index];
  move_elements(Layout{array.address, array.dims}, dense_layout(array, from),
                array.dims, array.rank, array.size);
}

char* VM::temp_array(const s::uint32_t* ip, s::uint64_t bytes) {
  try {
    if (bytes <= UINT32_MAX) return mTemps.allocate(bytes);
  } catch (const s::bad_alloc&) {
  }
  fail(ip, "no memory for the " + s::to_string(bytes) +
       " bytes of an array expression");
}

void VM::make_temporary(
    const s::uint32_t* ip,
    s::uint32_t index,
    s::span<const s::uint64_t> extents,
    s::uint64_t count,
    s::uint64_t size)
{
  Array& array = mArrays[index];
  s::uint64_t bytes = 0;
  if (size > UINT32_MAX or __builtin_mul_overflow(size, count, &bytes) or
      bytes > UINT32_MAX)
    fail(ip, "an array expression has more than " + s::to_string(UINT32_MAX) +
         " bytes");
  array.size = static_cast<s::uint32_t>(size);
  array.count = count;
  s::uint64_t stride = size;
  for (s::size_t i = 0; i < extents.size(); ++i) {
    array.dims[i] = ArrayDim{1, static_cast<s::int64_t>(extents[i]),
                             extents[i], stride};
    // of an empty array it does not matter
    stride *= extents[i];
  }
  array.address = reinterpret_cast<s::uintptr_t>(temp_array(ip, bytes));
  array.extent = bytes;
  auto held = static_cast<s::uint32_t>(bytes);
  mRefs[mChunk.arrays[index].ref] = Ref{array.address, held,
                                        array.text ? array.size : held};
}

bool VM::open_elements(const s::uint32_t* ip) {
  mRows = Rows{};
  mLanded = 0;
  s::uint32_t target = ip[2];
  const s::uint32_t* arrays = ip + 4;
  s::uint32_t count = ip[0] - 3;
  unsigned char* cells = mStorage.get() + ip[1];
  auto set_cursor = [cells](s::size_t i, Slot address, s::uint64_t step) {
    unsigned char* cursor = cells + ElementCells::cursor(0, i);
    store_as(cursor, address);
    store_as(cursor + ElementCells::STEP, step);
  };
  const ArrayDesc* to = target == NO_ARRAY ? nullptr : &mChunk.arrays[target];
  bool temporary = to != nullptr and to->temporary;
  s::uint64_t size = 0;
  if (temporary)
    size = to->type.varlen ? mRefs[to->ref].length : to->type.size;
  if (count == 0) {
    // the mask is false: the values are none
    mArrays[target].count = 0;
    mArrays[target].size = static_cast<s::uint32_t>(size);
    mArrays[target].address = reinterpret_cast<s::uintptr_t>(cells);
    return false;
  }
  s::uint32_t like = to != nullptr and not temporary ? target : arrays[0];
  const Array& shape = mArrays[like];
  Slot destination = 0;
  if (like == target) destination = layout(ip, target).address;
  // Values that an element stored before them would change. With elements of
  // one size those of an array that begins at or after the target are safe:
  // both go up in the same steps. Of sections stores_apart() tells.
  bool overlaps = false;
  bool strided = shape.strided;
  s::uint64_t elements = shape.count;
  s::uint64_t end = destination + elements * shape.size;
  for (s::uint32_t i = 0; i < count; ++i) {
    Slot address = layout(ip, arrays[i]).address;
    if (arrays[i] != like) check_shapes(ip, like, arrays[i]);
    const Array& array = mArrays[arrays[i]];
    strided = strided or array.strided;
    set_cursor(i + 1, address, array.size);
    if (like != target or overlaps or elements == 0) continue;
    if (shape.strided or array.strided)
      overlaps = not may_store(target, arrays[i]);
    else
      overlaps = address < end and
                 destination < address + elements * array.size and
                 (address < destination or array.size != shape.size);
  }
  if (temporary) {
    s::uint64_t extents[MAX_RANK];
    for (s::uint32_t i = 0; i < shape.rank; ++i)
      extents[i] = shape.dims[i].declared();
    make_temporary(ip, target, s::span(extents, shape.rank), elements, size);
    destination = mArrays[target].address;
  } else if (overlaps) {
    destination = mLanded = reinterpret_cast<s::uintptr_t>(
        temp_array(ip, elements * shape.size));
  }
  if (to != nullptr) set_cursor(0, destination, mArrays[target].size);
  store_as(cells, elements - 1);
  mElementTemps = mTemps.top;
  if (elements == 0) return false;
  if (not strided) return true;

  mLayouts.clear();
  mLayouts.push_back(mLanded != 0 ? dense_layout(shape, mLanded)
                     : Layout{destination, to == nullptr
                                  ? shape.dims : mArrays[target].dims});
  for (s::uint32_t i = 0; i < count; ++i)
    mLayouts.push_back(layout(ip, arrays[i]));
  mRows.open(mLayouts, shape.dims, shape.rank);
  for (s::uint32_t i = 0; i <= count; ++i)
    store_as(cells + ElementCells::cursor(ElementCells::STEP, i),
             mLayouts[i].step);
  store_as(cells, mRows.count - 1);
  return true;
}

bool VM::next_row(const s::uint32_t* ip) {
  if (not mRows.next()) return false;
  unsigned char* cells = mStorage.get() + ip[0];
  s::size_t first = (ip[1] - ElementCells::cursor(ip[0], 0)) /
                    ElementCells::CURSOR;
  for (s::size_t i = first; i < first + ip[2]; ++i)
    store_as(cells + ElementCells::cursor(0, i), mRows.start(mLayouts[i]));
  store_as(cells, mRows.count - 1);
  return true;
}

// The cursor is past the last value: a temporary array has as many as there
// were, those that overlap what they were computed of go to their array now.
void VM::close_elements(const s::uint32_t* ip) {
  Array& array = mArrays[ip[0]];
  if (mChunk.arrays[ip[0]].temporary) {
    auto end = load_as<Slot>(mStorage.get() + ip[1]);
    if (array.size != 0) array.count = (end - array.address) / array.size;
    return;
  }
  if (mLanded != 0) scatter(ip[0], mLanded);
}

} // namespace f77i
