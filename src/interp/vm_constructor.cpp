#include <vm.h>

#include <cstring>

#include <algorithm>

#include <arith.h>
#include <array_layout.h>

// The values of array constructors (ADR-063). While one is built, its array
// has count elements so far and memory for extent bytes, among the temporary
// texts; the memory doubles as needed, and what it had before is freed.

namespace f77i {

namespace {

// text cut or padded to size characters
void fit_text(unsigned char* to, s::size_t size, s::string_view text) {
  s::size_t given = s::min(text.size(), size);
  s::memcpy(to, text.data(), given);
  s::memset(to + given, ' ', size - given);
}

} // namespace

// There is no memory until the first element. Texts have the length of the
// first one if neither a type nor a constant gives it: the size is NO_LENGTH
// until then.
void VM::begin_build(const s::uint32_t* ip) {
  Array& array = mArrays[ip[0]];
  const ArrayDesc& desc = mChunk.arrays[ip[0]];
  array.count = 0;
  array.extent = 0;
  array.strided = false;
  array.address = 0;
  array.size = not desc.type.varlen
      ? static_cast<s::uint32_t>(desc.type.size)
      : ip[1] != 0 ? mRefs[desc.ref].length : NO_LENGTH;
}

// An array for count elements has no place.
void VM::too_large(const s::uint32_t* ip, s::uint64_t count) const {
  fail(ip, "an array constructor has more than " +
       (count > mMaxElements ? s::to_string(mMaxElements) + " elements"
                             : s::to_string(UINT32_MAX) + " bytes"));
}

// Memory for count more elements, all of them at once if their number is
// constant.
void VM::grow_build(
    const s::uint32_t* ip,
    s::uint32_t index,
    s::uint64_t count)
{
  Array& array = mArrays[index];
  const ArrayDesc& desc = mChunk.arrays[index];
  s::uint64_t used = array.count * array.size;
  s::uint64_t needed = 0;
  if (__builtin_add_overflow(array.count, count, &count) or
      count > mMaxElements or
      __builtin_mul_overflow(count, s::uint64_t{array.size}, &needed) or
      needed > UINT32_MAX)
    too_large(ip, count);
  if (needed <= array.extent and array.address != 0) return;
  constexpr s::uint64_t FIRST = 64;
  s::uint64_t size = s::max({needed, 2 * array.extent, FIRST});
  if (desc.adjustable == 0) {
    s::uint64_t all = 0;
    if (__builtin_mul_overflow(desc.dims[0].extent, s::uint64_t{array.size},
                               &all) or all > UINT32_MAX)
      too_large(ip, UINT64_MAX);
    size = s::max(needed, all);
  }
  size = s::min(size, s::uint64_t{UINT32_MAX});
  char* to = temp_array(ip, size, true);
  if (array.address != 0) {
    s::memcpy(to, bytes_at(array.address), used);
    mTemps.free_own(reinterpret_cast<const char*>(bytes_at(array.address)));
  }
  array.address = reinterpret_cast<s::uintptr_t>(to);
  array.extent = size;
}

void VM::set_build_length(
    const s::uint32_t* ip,
    s::uint32_t index,
    s::uint64_t length,
    bool fits)
{
  Array& array = mArrays[index];
  if (array.size == NO_LENGTH and length < NO_LENGTH)
    array.size = static_cast<s::uint32_t>(length);
  if (array.size != length and not fits)
    fail(ip, different_lengths(array.size, length));
}

void VM::append_text(const s::uint32_t* ip, s::string_view text) {
  set_build_length(ip, ip[0], text.size(), ip[1] != 0);
  Array& array = mArrays[ip[0]];
  s::uint64_t used = array.count * array.size;
  if (array.address == 0 or array.extent - used < array.size)
    grow_build(ip, ip[0], 1);
  fit_text(bytes_at(array.address) + used, array.size, text);
  ++array.count;
}

void VM::append_array(const s::uint32_t* ip) {
  const Array& source = mArrays[ip[1]];
  Layout from = layout(ip, ip[1]);
  if (source.text)
    set_build_length(ip, ip[0], source.size, ip[2] != 0);
  if (source.count == 0) return;
  grow_build(ip, ip[0], source.count);
  Array& array = mArrays[ip[0]];
  Slot to = array.address + array.count * array.size;
  if (array.size == source.size) {
    if (source.size != 0)
      move_elements(dense_layout(source, to), from, source.dims, source.rank,
                    source.size);
  } else {
    // elements of another length, first one after the other
    Slot at = source.address;
    if (source.strided) {
      at = reinterpret_cast<s::uintptr_t>(
          temp_array(ip, source.count * source.size));
      if (source.size != 0)
        move_elements(dense_layout(source, at), from, source.dims,
                      source.rank, source.size);
    }
    for (s::uint64_t i = 0; i < source.count; ++i)
      fit_text(bytes_at(to + i * array.size), array.size,
               s::string_view(reinterpret_cast<const char*>(
                                  bytes_at(at + i * source.size)),
                              source.size));
  }
  array.count += source.count;
}

void VM::finish_build(const s::uint32_t* ip) {
  Array& array = mArrays[ip[0]];
  if (array.size == NO_LENGTH) array.size = 0;
  if (array.address == 0)
    array.address = reinterpret_cast<s::uintptr_t>(temp_array(ip, 0));
  array.dims[0] = ArrayDim{1, static_cast<s::int64_t>(array.count),
                           array.count, array.size};
  array.extent = array.count * array.size;
  auto held = static_cast<s::uint32_t>(array.extent);
  mRefs[mChunk.arrays[ip[0]].ref] = Ref{array.address, held,
                                        array.text ? array.size : held};
}

// ------------------------------------------------------------------
// the trips of an implied DO
// ------------------------------------------------------------------

// Memory for the elements of all trips, before the first one, if each has as
// many. limits are the first and the last value of the variable and the step.
void VM::reserve_trips(const s::uint32_t* ip, const Slot* limits) {
  const Array& array = mArrays[ip[1]];
  s::int64_t first = slot_int(limits[0]);
  s::int64_t last = slot_int(limits[1]);
  s::int64_t step = slot_int(limits[2]);
  // DO_I has an error for a step of 0
  if (ip[2] == 0 or step == 0 or no_iterations(first, last, step) or
      array.size == NO_LENGTH)
    return;
  s::uint64_t count = 0;
  if (__builtin_add_overflow(iterations(first, last, step), 1, &count) or
      __builtin_mul_overflow(count, s::uint64_t{ip[2]}, &count))
    count = UINT64_MAX;
  grow_build(ip, ip[1], count);
}

// Remembers which memory is used, and how much the elements have.
void VM::mark_trip(const s::uint32_t* ip) {
  unsigned char* cells = mStorage.get() + ip[0];
  store_as(cells, mTemps.top.block);
  store_as(cells + 8, mTemps.top.used);
  store_as(cells + 16, mArrays[ip[1]].extent);
}

// Gives back what the trip used, unless the elements have moved in it: that
// happens for a few trips only, since their memory doubles. The memory after
// a move is larger, but it can be at the place of a block freed before.
void VM::free_trip(const s::uint32_t* ip) {
  const unsigned char* cells = mStorage.get() + ip[0];
  if (load_as<s::uint64_t>(cells + 16) != mArrays[ip[1]].extent)
    return mark_trip(ip);
  mTemps.release(TempText::Mark{load_as<s::size_t>(cells),
                                load_as<s::size_t>(cells + 8)});
}

} // namespace f77i
