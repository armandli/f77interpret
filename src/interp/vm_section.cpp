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

} // namespace f77i
