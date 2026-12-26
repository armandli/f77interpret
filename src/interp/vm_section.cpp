#include <vm.h>

#include <arith.h>
#include <array_layout.h>
#include <parser_util.h>

// Array sections (ADR-061): parts of an array that are arrays themselves,
// with other steps between their elements.

namespace f77i {

void VM::open_section(const s::uint32_t* ip, const Slot* at) {
  Array& array = mArrays[ip[0]];
  const Array& parent = mArrays[ip[1]];
  Slot offset = 0;
  s::uint32_t rank = 0;
  for (s::uint32_t i = 0; i < parent.rank; ++i) {
    if ((ip[2] >> i & 1) == 0) continue;
    const ArrayDim& dim = parent.dims[i];
    auto given = [&](s::uint32_t dims, s::int64_t missing) {
      return (dims >> i & 1) != 0 ? slot_int(*at++) : missing;
    };
    s::int64_t first = given(ip[3], dim.lower);
    s::int64_t last = given(ip[4], dim.upper);
    s::int64_t step = given(ip[5], 1);
    if (step == 0) fail(ip, zero_stride(mChunk.arrays[ip[1]], i));
    s::uint64_t count = subscript_count(first, last, step);
    if (count > INT64_MAX)
      fail(ip, "a section of the array " + quoted(mChunk.arrays[ip[1]].name) +
           " has too many elements");
    if (count != 0) {
      last = wrap_add(first, wrap_mul(static_cast<s::int64_t>(count - 1),
                                      step));
      for (s::int64_t subscript : {first, last})
        if (static_cast<Slot>(subscript) - static_cast<Slot>(dim.lower) >=
            dim.extent)
          bad_index(ip, ip[1], i, subscript);
      offset += (static_cast<Slot>(first) - static_cast<Slot>(dim.lower)) *
                dim.stride;
    }
    array.dims[rank++] = ArrayDim{1, static_cast<s::int64_t>(count), count,
                                  dim.stride * static_cast<Slot>(step)};
  }
  array.address = parent.address + offset;
  array.size = parent.size;
  settle_section(ip);
}

void VM::settle_section(const s::uint32_t* ip) {
  Array& array = mArrays[ip[0]];
  const Array& parent = mArrays[ip[1]];
  Slot offset = array.address - parent.address;
  // of the last byte of all elements, and one
  Slot end = offset + array.size;
  array.count = 1;
  array.strided = false;
  for (s::uint32_t i = 0; i < array.rank; ++i) {
    const ArrayDim& dim = array.dims[i];
    if (dim.extent > 1) {
      array.strided = array.strided or
                      dim.stride != array.count * array.size;
      if (slot_int(dim.stride) > 0) end += (dim.extent - 1) * dim.stride;
    }
    if (array.count != 0 and
        __builtin_mul_overflow(array.count, dim.extent, &array.count))
      array.count = UINT64_MAX;
  }
  if (array.count == 0) {
    array.strided = false;
    array.extent = 0;
  } else {
    if (end > parent.extent) bad_element(ip, ip[1]);
    array.extent = parent.extent - offset;
  }
  auto held = static_cast<s::uint32_t>(array.extent);
  mRefs[mChunk.arrays[ip[0]].ref] =
      Ref{array.address, held, array.text ? array.size : held};
}

void VM::place_section(const s::uint32_t* ip, const Slot* at) {
  s::uint32_t index = ip[0];
  Array& array = mArrays[index];
  const Array& parent = mArrays[ip[1]];
  for (s::uint32_t i = 0; i < parent.rank; ++i) {
    if ((ip[2] >> i & 1) != 0) continue;
    const ArrayDim& dim = parent.dims[i];
    Slot steps = *at - static_cast<Slot>(dim.lower);
    if (steps >= dim.extent) bad_index(ip, ip[1], i, slot_int(*at));
    array.address += steps * dim.stride;
    ++at;
  }
  settle_section(ip);
  s::uint32_t given = ip[3];
  if (given == 0) return;
  s::int64_t first = (given & SUBSTR_FIRST) != 0 ? slot_int(*at++) : 1;
  s::int64_t last = (given & SUBSTR_LAST) != 0 ? slot_int(*at) : array.size;
  Ref& ref = mRefs[mChunk.arrays[index].ref];
  if (array.count == 0) {
    // gfortran does not check them then, and LEN gives their length
    s::uint64_t length = subscript_count(first, last, 1);
    if (length >= NO_LENGTH)
      fail(ip, "the length " + s::to_string(length) + " of a substring of " +
           quoted(mChunk.arrays[ip[1]].name) + " is too large");
    ref.length = static_cast<s::uint32_t>(length);
  } else {
    // the name is the last operand
    ref = substring_ref(ip + 5, ref, first, last);
  }
  array.address = ref.address;
  array.size = ref.length;
  settle_section(ip);
}

bool VM::is_contiguous(const Array& array) {
  s::uint64_t stride = array.size;
  for (s::uint32_t i = 0; i < array.rank; ++i) {
    if (array.dims[i].stride != stride) return false;
    stride *= array.dims[i].declared();
  }
  return true;
}

void VM::gather(const s::uint32_t* ip) {
  const Array& array = mArrays[ip[0]];
  if (not array.strided and ip[1] == 0) return;
  s::uint64_t bytes = array.count * array.size;
  Slot to = reinterpret_cast<s::uintptr_t>(temp_array(ip, bytes));
  if (bytes != 0)
    move_elements(dense_layout(array, to), Layout{array.address, array.dims},
                  array.dims, array.rank, array.size);
  auto held = static_cast<s::uint32_t>(bytes);
  mRefs[mChunk.arrays[ip[0]].ref] = Ref{to, held,
                                        array.text ? array.size : held};
}

// ------------------------------------------------------------------
// sections in the loops and assignments of vm_array.cpp, which are as fast
// for arrays of a few elements as if there were none: nothing here is inlined
// ------------------------------------------------------------------

// Where GATHER has copied the elements to.
Slot VM::copy_address(s::uint32_t index) const {
  return mRefs[mChunk.arrays[index].ref].address;
}

void VM::fill_section(const Array& array, const unsigned char* value) const {
  constexpr ArrayDim NO_STEPS[MAX_RANK] = {};
  move_elements(Layout{array.address, array.dims},
                Layout{reinterpret_cast<s::uintptr_t>(value), NO_STEPS},
                array.dims, array.rank, array.size);
}

void VM::copy_section(const s::uint32_t* ip) {
  const Array& target = mArrays[ip[0]];
  const Array& source = mArrays[ip[1]];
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
  check_extent(ip, index);
  const Array& array = mArrays[index];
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

// The loop of open_elements, whose elements are stored from destination on,
// has sections: it goes by rows.
void VM::open_rows(const s::uint32_t* ip, Slot destination) {
  s::uint32_t target = ip[2];
  const s::uint32_t* arrays = ip + 4;
  s::uint32_t count = ip[0] - 3;
  unsigned char* cells = mStorage.get() + ip[1];
  bool stores = target != NO_ARRAY;
  const Array& shape = mArrays[
      stores and not mChunk.arrays[target].temporary ? target : arrays[0]];
  mLayouts.clear();
  mLayouts.push_back(mLanded != 0 ? dense_layout(shape, mLanded)
                     : Layout{destination, stores ? mArrays[target].dims
                                                  : shape.dims});
  for (s::uint32_t i = 0; i < count; ++i)
    mLayouts.push_back(layout(ip, arrays[i]));
  mRows.open(mLayouts, shape.dims, shape.rank);
  for (s::uint32_t i = 0; i <= count; ++i)
    store_as(cells + ElementCells::cursor(ElementCells::STEP, i),
             mLayouts[i].step);
  store_as(cells, mRows.count - 1);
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

} // namespace f77i
