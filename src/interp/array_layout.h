#ifndef F77INTERPRET_INTERP_ARRAY_LAYOUT_H
#define F77INTERPRET_INTERP_ARRAY_LAYOUT_H

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <span>

#include <alias.h>
#include <arith.h>
#include <chunk.h>
#include <typing.h>

namespace f77i {

// Where the elements of arrays are whose steps between them may be any,
// also negative: array sections (ADR-061). Addresses are computed modulo
// 2**64, so a negative step is one like any other.

// An array: the address of its first element and the steps along its
// dimensions; those that count its elements are of another one with the same
// shape.
struct Layout {
  Slot address;
  const ArrayDim* dims;       // only their strides count
  s::uint64_t step = 0;       // to the next element of a row (Rows)
};

// How many subscripts there are from first to last by step, which is not 0.
// Only for all values of an INTEGER*8 it is one less, which no array has.
inline s::uint64_t subscript_count(
    s::int64_t first,
    s::int64_t last,
    s::int64_t step)
{
  if (step > 0 ? first > last : first < last) return 0;
  auto from = static_cast<s::uint64_t>(first);
  auto to = static_cast<s::uint64_t>(last);
  auto by = static_cast<s::uint64_t>(step);
  s::uint64_t steps = step > 0 ? (to - from) / by : (from - to) / (0 - by);
  return s::max(steps + 1, steps);
}

// The elements of arrays of one shape in array element order, as rows whose
// elements follow each other in even steps in each of the arrays.
struct Rows {
  // sets the steps in arrays; none of the dimensions of shape is empty
  void open(
      s::span<Layout> arrays,
      const ArrayDim* shape,
      s::uint32_t rank);
  // Moves to the next row; false if there is none.
  bool next();
  // there are no rows to go to from here on
  void close() { mFirst = mRank = 0; }
  bool are_open() const { return mFirst != mRank; }
  // where the row begins in one of the arrays
  Slot start(const Layout& array) const;

  s::uint64_t count = 0;      // elements of a row

private:
  const ArrayDim* mShape = nullptr;
  s::uint32_t mFirst = 0;     // of the dimensions that rows go along
  s::uint32_t mRank = 0;
  s::uint64_t mNext[MAX_RANK];        // subscripts of the row in them, from 0
};

// The elements of an array by their number.
struct ElementPlaces {
  Slot at(s::uint64_t i) const;

  Slot address = 0;
  const ArrayDim* dims = nullptr;
  s::uint32_t rank = 0;
};

// An array with vector subscripts (ADR-065). Along some of its dimensions, bit
// i of lists for the dimension i, the elements lie at any places: the stride
// is the address of a list of their distances from address in bytes.
struct ListedLayout {
  static Slot listed(Slot list, s::uint64_t i) {
    return load_as<Slot>(reinterpret_cast<const unsigned char*>(
        static_cast<s::uintptr_t>(list + 8 * i)));
  }
  Slot distance(s::uint32_t dim, s::uint64_t i) const {
    Slot stride = dims[dim].stride;
    return (lists >> dim & 1) != 0 ? listed(stride, i) : i * stride;
  }
  // Calls work(address) for the elements in array element order until it
  // returns false. There is at least one.
  template <typename Work>
  void each(Work work) const;

  Slot address;
  const ArrayDim* dims;
  s::uint32_t rank;
  s::uint32_t lists;
};

template <typename Work>
void ListedLayout::each(Work work) const {
  s::uint64_t next[MAX_RANK] = {};    // subscripts from 0, not of the first
  s::uint64_t count = dims[0].declared();
  Slot stride = dims[0].stride;
  bool list = (lists & 1) != 0;
  while (true) {
    Slot row = address;
    for (s::uint32_t dim = 1; dim < rank; ++dim)
      row += distance(dim, next[dim]);
    for (s::uint64_t i = 0; i < count; ++i)
      if (not work(row + (list ? listed(stride, i) : i * stride))) return;
    s::uint32_t dim = 1;
    while (dim < rank and ++next[dim] == dims[dim].declared())
      next[dim++] = 0;
    if (dim >= rank) return;
  }
}

// Copies the elements of from, size bytes each, one after the other to the
// address to and those that follow.
void gather_elements(const ListedLayout& from, Slot to, s::uint64_t size);
// The other way round: the elements of to get the values that begin step bytes
// from each other, 0 for all the same.
void scatter_elements(
    const ListedLayout& to,
    Slot from,
    s::uint64_t step,
    s::uint64_t size);

// Copies the elements of from, size bytes each, to those of to, one after the
// other. There is at least one.
void move_elements(
    Layout to,
    Layout from,
    const ArrayDim* shape,
    s::uint32_t rank,
    s::uint64_t size);

// Whether elements of from, size bytes each, may be read after the element of
// to with the same number or an earlier one has been stored, without any
// change to them. There is at least one element, and those of each array are
// the ones of a section.
bool stores_apart(
    const Layout& to,
    s::uint64_t to_size,
    const Layout& from,
    s::uint64_t size,
    const ArrayDim* shape,
    s::uint32_t rank);

} // namespace f77i

#endif // F77INTERPRET_INTERP_ARRAY_LAYOUT_H
