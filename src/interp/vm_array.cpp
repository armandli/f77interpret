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
  Slot data[2];
  put_array(ip, ip[0], data);
  const Array& array = mArrays[ip[0]];
  auto bytes = static_cast<s::size_t>(array.count * array.size);
  if (bytes == 0) return;
  const unsigned char* value = mStorage.get() + ip[1];
  if (array.text) value = bytes_at(load_as<Slot>(value));
  unsigned char* to = bytes_at(data[0]);
  s::memcpy(to, value, array.size);
  // the elements that have it are copied to as many after them
  for (s::size_t done = array.size; done < bytes; done *= 2)
    s::memcpy(to + done, to, s::min(done, bytes - done));
}

void VM::copy_array(const s::uint32_t* ip) const {
  Slot to[2];
  Slot from[2];
  put_array(ip, ip[0], to);
  put_array(ip, ip[1], from);
  check_shapes(ip, ip[0], ip[1]);
  s::memmove(bytes_at(to[0]), bytes_at(from[0]),
             static_cast<s::size_t>(to[1] * mArrays[ip[0]].size));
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
  Slot destination[2] = {0, 0};
  if (like == target) put_array(ip, target, destination);
  // Values that an element stored before them would change. With elements of
  // one size those of an array that begins at or after the target are safe:
  // both go up in the same steps.
  bool overlaps = false;
  s::uint64_t end = destination[0] + destination[1] * mArrays[like].size;
  for (s::uint32_t i = 0; i < count; ++i) {
    Slot data[2];
    put_array(ip, arrays[i], data);
    if (arrays[i] != like) check_shapes(ip, like, arrays[i]);
    const Array& array = mArrays[arrays[i]];
    set_cursor(i + 1, data[0], array.size);
    if (like == target)
      overlaps = overlaps or
                 (data[0] < end and
                  destination[0] < data[0] + data[1] * array.size and
                  (data[0] < destination[0] or
                   array.size != mArrays[like].size));
  }
  s::uint64_t elements = mArrays[like].count;
  if (temporary) {
    s::uint64_t extents[MAX_RANK];
    const Array& shape = mArrays[like];
    for (s::uint32_t i = 0; i < shape.rank; ++i)
      extents[i] = shape.dims[i].declared();
    make_temporary(ip, target, s::span(extents, shape.rank), elements, size);
    destination[0] = mArrays[target].address;
  } else if (overlaps) {
    destination[0] = reinterpret_cast<s::uintptr_t>(
        temp_array(ip, elements * mArrays[like].size));
  }
  if (to != nullptr) set_cursor(0, destination[0], mArrays[target].size);
  store_as(cells, elements - 1);
  mElementTemps = mTemps.top;
  return elements != 0;
}

// The cursor is past the last value: a temporary array has as many as there
// were, those that overlap what they were computed of go to their array now.
void VM::close_elements(const s::uint32_t* ip) {
  Array& array = mArrays[ip[0]];
  auto end = load_as<Slot>(mStorage.get() + ip[1]);
  if (mChunk.arrays[ip[0]].temporary) {
    if (array.size != 0) array.count = (end - array.address) / array.size;
    return;
  }
  s::uint64_t bytes = array.count * array.size;
  if (end != array.address + bytes)
    s::memcpy(bytes_at(array.address), bytes_at(end - bytes),
              static_cast<s::size_t>(bytes));
}

} // namespace f77i
