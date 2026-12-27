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
  // else SECTION_LIST goes on
  if (rank == array.rank) settle_section(ip);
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
  if (ip[3] == 0) return;
  cut_section(ip + 5, index, ip[1], ip[3], at);
  settle_section(ip);
}

void VM::cut_section(
    const s::uint32_t* ip,
    s::uint32_t index,
    s::uint32_t parent,
    s::uint32_t given,
    const Slot* at)
{
  Array& array = mArrays[index];
  s::int64_t first = (given & SUBSTR_FIRST) != 0 ? slot_int(*at++) : 1;
  s::int64_t last = (given & SUBSTR_LAST) != 0 ? slot_int(*at) : array.size;
  Ref& ref = mRefs[mChunk.arrays[index].ref];
  if (array.count == 0) {
    // gfortran does not check them then, and LEN gives their length
    s::uint64_t length = subscript_count(first, last, 1);
    if (length >= NO_LENGTH)
      fail(ip, "the length " + s::to_string(length) + " of a substring of " +
           quoted(mChunk.arrays[parent].name) + " is too large");
    ref.length = static_cast<s::uint32_t>(length);
  } else {
    ref = substring_ref(ip, ref, first, last);
  }
  array.address = ref.address;
  array.size = ref.length;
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
  if (array.list != 0) return gather_listed(ip);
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

void VM::fill_section(const s::uint32_t* ip, const unsigned char* value) {
  const Array& array = mArrays[ip[0]];
  if (array.list != 0)
    return scatter_elements(listed_layout(ip, ip[0]),
                            reinterpret_cast<s::uintptr_t>(value), 0,
                            array.size);
  constexpr ArrayDim NO_STEPS[MAX_RANK] = {};
  move_elements(Layout{array.address, array.dims},
                Layout{reinterpret_cast<s::uintptr_t>(value), NO_STEPS},
                array.dims, array.rank, array.size);
}

void VM::copy_section(const s::uint32_t* ip) {
  const Array& target = mArrays[ip[0]];
  if (target.list != 0) return copy_listed(ip);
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
  if (target.list != 0) return false;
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
void VM::scatter(const s::uint32_t* ip, s::uint32_t index, Slot from) {
  const Array& array = mArrays[index];
  if (array.list != 0)
    return scatter_elements(listed_layout(ip, index), from, array.size,
                            array.size);
  move_elements(Layout{array.address, array.dims}, dense_layout(array, from),
                array.dims, array.rank, array.size);
}

// ------------------------------------------------------------------
// vector subscripts (ADR-065): what reads a section gets a copy, what stores
// in one finds the places of the elements when all values are there
// ------------------------------------------------------------------

// The shape of the section, and where its elements would begin if each vector
// subscript were the lower bound. The operands stay the only note of these
// subscripts, which are read when the elements are used.
void VM::open_list_section(const s::uint32_t* ip, const Slot* at) {
  s::uint32_t index = ip[1];
  s::uint32_t from = ip[2];
  s::uint32_t along = ip[3];
  s::uint32_t given = ip[4];
  s::uint32_t vectors = ip[6];
  Array& array = mArrays[index];
  const Array& parent = mArrays[from];
  // SECTION has put the dimensions of triplets first
  if (along == 0) array.address = parent.address;
  auto triplet = static_cast<s::uint32_t>(s::popcount(along));
  s::uint32_t dim = array.rank;
  const s::uint32_t* arrays = ip + 1 + ip[0];
  for (s::uint32_t i = parent.rank; i-- > 0;) {
    if ((along >> i & 1) != 0) {
      array.dims[--dim] = array.dims[--triplet];
    } else if ((vectors >> i & 1) != 0) {
      s::uint64_t count = mArrays[*--arrays].count;
      array.dims[--dim] = ArrayDim{1, static_cast<s::int64_t>(count), count,
                                   0};
    }
  }
  for (s::uint32_t i = 0; i < parent.rank; ++i) {
    if (((along | vectors) >> i & 1) != 0) continue;
    const ArrayDim& d = parent.dims[i];
    Slot steps = *at - static_cast<Slot>(d.lower);
    if (steps >= d.extent) bad_index(ip, from, i, slot_int(*at));
    array.address += steps * d.stride;
    ++at;
  }
  array.size = parent.size;
  array.count = 1;
  s::uint64_t bytes = 0;
  bool empty = false;
  bool large = false;
  for (s::uint32_t i = 0; i < array.rank; ++i) {
    s::uint64_t n = array.dims[i].extent;
    empty = empty or n == 0;
    large = large or __builtin_mul_overflow(array.count, n, &array.count) or
            __builtin_mul_overflow(array.count, s::uint64_t{array.size},
                                   &bytes);
  }
  if (empty) array.count = 0;
  else if (large)
    fail(ip, "a section of the array " + quoted(mChunk.arrays[from].name) +
         " has too many elements");
  Slot offset = array.address - parent.address;
  array.extent = parent.extent > offset ? parent.extent - offset : 0;
  array.strided = array.count != 0;
  array.list = static_cast<s::uint32_t>(ip - mChunk.code.data());
  auto held = static_cast<s::uint32_t>(array.extent);
  Ref& ref = mRefs[mChunk.arrays[index].ref];
  ref = Ref{array.address, held, array.text ? array.size : held};
  if (given != 0) cut_section(ip + 6, index, from, given, at);
  if (empty) check_vectors(ip);
}

template <typename Work>
void VM::each_subscript(
    const s::uint32_t* ip,
    s::uint32_t vector,
    s::uint32_t from,
    s::uint32_t dim,
    Slot extent,
    Work work) const
{
  const Array& subscripts = mArrays[vector];
  auto lower = static_cast<Slot>(mArrays[from].dims[dim].lower);
  check_extent(ip, vector);
  // GATHER has copied a section with gaps
  const unsigned char* at = bytes_at(
      subscripts.strided ? mRefs[mChunk.arrays[vector].ref].address
                         : subscripts.address);
  for (s::uint64_t n = subscripts.count; n > 0; --n) {
    s::int64_t subscript = load_int(at, subscripts.size);
    Slot steps = static_cast<Slot>(subscript) - lower;
    if (steps >= extent) bad_index(ip, from, dim, subscript);
    work(steps);
    at += subscripts.size;
  }
}

void VM::check_vectors(const s::uint32_t* ip) {
  const Array& array = mArrays[ip[1]];
  const Array& parent = mArrays[ip[2]];
  const s::uint32_t* arrays = ip + 1 + ip[0];
  s::uint32_t dim = array.rank;
  for (s::uint32_t i = parent.rank; i-- > 0;) {
    bool vector = (ip[6] >> i & 1) != 0;
    if (not vector and (ip[3] >> i & 1) == 0) continue;
    if (array.dims[--dim].extent == 0) return;
    if (not vector) continue;
    // an assumed size has no upper bound, and here no element is outside
    bool open = mChunk.arrays[ip[2]].assumed and i + 1 == parent.rank;
    each_subscript(ip, *--arrays, ip[2], i,
                   open ? Slot{1} << 63 : parent.dims[i].extent, [](Slot) {});
  }
}

ListedLayout VM::listed_layout(const s::uint32_t* ip, s::uint32_t index) {
  Array& array = mArrays[index];
  const s::uint32_t* operands = mChunk.code.data() + array.list + 1;
  const Array& parent = mArrays[operands[1]];
  s::uint32_t along = operands[2];
  s::uint32_t vectors = operands[5];
  const s::uint32_t* arrays = operands + 6;
  ListedLayout layout{array.address, array.dims, array.rank, 0};
  // of the last byte of all elements, and one
  Slot end = array.address - parent.address + array.size;
  s::uint32_t dim = 0;
  for (s::uint32_t i = 0; i < parent.rank; ++i) {
    if ((along >> i & 1) != 0) {
      const ArrayDim& d = array.dims[dim++];
      if (slot_int(d.stride) > 0) end += (d.extent - 1) * d.stride;
      continue;
    }
    if ((vectors >> i & 1) == 0) continue;
    auto list = reinterpret_cast<s::uintptr_t>(
        temp_array(ip, 8 * mArrays[*arrays].count));
    Slot largest = 0;
    unsigned char* to = bytes_at(list);
    const ArrayDim& d = parent.dims[i];
    each_subscript(ip, *arrays++, operands[1], i, d.extent, [&](Slot steps) {
      steps *= d.stride;
      largest = s::max(largest, steps);
      store_as(to, steps);
      to += 8;
    });
    end += largest;
    layout.lists |= 1U << dim;
    array.dims[dim++].stride = list;
  }
  // in a dummy that is larger than its actual argument
  if (end > parent.extent) bad_element(ip, operands[1]);
  return layout;
}

void VM::gather_listed(const s::uint32_t* ip) {
  Array& array = mArrays[ip[0]];
  if (array.count > mMaxElements)
    fail(ip, "an array in a constant expression has more than " +
         s::to_string(mMaxElements) + " elements");
  s::uint64_t bytes = array.count * array.size;
  Slot to = reinterpret_cast<s::uintptr_t>(temp_array(ip, bytes));
  if (array.count != 0)
    gather_elements(listed_layout(ip, ip[0]), to, array.size);
  s::uint64_t stride = array.size;
  for (s::uint32_t i = 0; i < array.rank; ++i) {
    array.dims[i].stride = stride;
    stride *= array.dims[i].extent;
  }
  array.address = to;
  array.extent = bytes;
  array.strided = false;
  array.list = 0;
  auto held = static_cast<s::uint32_t>(bytes);
  mRefs[mChunk.arrays[ip[0]].ref] = Ref{to, held,
                                        array.text ? array.size : held};
}

// COPY with such a target
void VM::copy_listed(const s::uint32_t* ip) {
  const Array& target = mArrays[ip[0]];
  const Array& source = mArrays[ip[1]];
  Layout from = layout(ip, ip[1]);
  check_shapes(ip, ip[0], ip[1]);
  if (target.count == 0) return;
  s::uint64_t bytes = source.count * source.size;
  const Array& parent = mArrays[mChunk.code[target.list + 2]];
  if (source.strided or
      (source.address < parent.address + parent.extent and
       parent.address < source.address + bytes)) {
    Slot copy = reinterpret_cast<s::uintptr_t>(temp_array(ip, bytes));
    move_elements(dense_layout(source, copy), from, source.dims, source.rank,
                  source.size);
    from.address = copy;
  }
  scatter(ip, ip[0], from.address);
}

// ------------------------------------------------------------------
// rows
// ------------------------------------------------------------------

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
