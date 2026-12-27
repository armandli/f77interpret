#include <array_layout.h>

#include <cassert>
#include <cstring>

#include <numeric>
#include <type_traits>

#include <arith.h>

namespace f77i {

namespace {

s::uint64_t magnitude(s::uint64_t step) {
  return static_cast<s::int64_t>(step) < 0 ? 0 - step : step;
}

unsigned char* pointer(Slot address) {
  return reinterpret_cast<unsigned char*>(static_cast<s::uintptr_t>(address));
}

template <typename T>
void copy_row(Layout to, Layout from, s::uint64_t count) {
  for (; count > 0; --count) {
    store_as(pointer(to.address), load_as<T>(pointer(from.address)));
    to.address += to.step;
    from.address += from.step;
  }
}

void copy_row(
    Layout to,
    Layout from,
    s::uint64_t count,
    s::uint64_t size)
{
  if (count == 1 or (to.step == size and from.step == size)) {
    s::memmove(pointer(to.address), pointer(from.address),
               static_cast<s::size_t>(count * size));
    return;
  }
  switch (size) {
  case 1:
    copy_row<s::uint8_t>(to, from, count);

  break; case 2:
    copy_row<s::uint16_t>(to, from, count);

  break; case 4:
    copy_row<s::uint32_t>(to, from, count);

  break; case 8:
    copy_row<s::uint64_t>(to, from, count);

  break; default:
    for (; count > 0; --count) {
      s::memmove(pointer(to.address), pointer(from.address),
                 static_cast<s::size_t>(size));
      to.address += to.step;
      from.address += from.step;
    }
  }
}

// Calls copy with a value of the type whose size is the one of the elements,
// or with a byte for the first of size bytes.
template <typename Copy>
void with_type(s::uint64_t size, Copy copy) {
  switch (size) {
  case 1: return copy(s::uint8_t{});
  case 2: return copy(s::uint16_t{});
  case 4: return copy(s::uint32_t{});
  case 8: return copy(s::uint64_t{});
  default: return copy(s::byte{});
  }
}

template <typename T>
void copy_element(Slot to, Slot from, s::uint64_t size) {
  if constexpr (s::is_same_v<T, s::byte>)
    s::memcpy(pointer(to), pointer(from), static_cast<s::size_t>(size));
  else
    store_as(pointer(to), load_as<T>(pointer(from)));
}

} // namespace

void gather_elements(const ListedLayout& from, Slot to, s::uint64_t size) {
  with_type(size, [&]<typename T>(T) {
    from.each([&](Slot at) {
      copy_element<T>(to, at, size);
      to += size;
      return true;
    });
  });
}

void scatter_elements(
    const ListedLayout& to,
    Slot from,
    s::uint64_t step,
    s::uint64_t size)
{
  with_type(size, [&]<typename T>(T) {
    to.each([&](Slot at) {
      copy_element<T>(at, from, size);
      from += step;
      return true;
    });
  });
}

void Rows::open(
    s::span<Layout> arrays,
    const ArrayDim* shape,
    s::uint32_t rank)
{
  count = 1;
  mShape = shape;
  mRank = rank;
  for (Layout& array : arrays)
    array.step = 0;
  for (mFirst = 0; mFirst < rank; ++mFirst) {
    s::uint64_t n = shape[mFirst].declared();
    if (n == 1) continue;
    bool goes_on = true;
    for (Layout& array : arrays) {
      s::uint64_t stride = array.dims[mFirst].stride;
      if (count == 1) array.step = stride;
      else goes_on = goes_on and stride == array.step * count;
    }
    if (not goes_on) break;
    count *= n;
  }
  for (s::uint32_t i = mFirst; i < rank; ++i)
    mNext[i] = 0;
}

bool Rows::next() {
  for (s::uint32_t i = mFirst; i < mRank; ++i) {
    if (++mNext[i] < mShape[i].declared()) return true;
    mNext[i] = 0;
  }
  return false;
}

Slot Rows::start(const Layout& array) const {
  Slot address = array.address;
  for (s::uint32_t i = mFirst; i < mRank; ++i)
    address += mNext[i] * array.dims[i].stride;
  return address;
}

Slot ElementPlaces::at(s::uint64_t i) const {
  Slot place = address;
  for (s::uint32_t dim = 0; i != 0; ++dim) {
    assert(dim < rank);
    s::uint64_t n = dims[dim].declared();
    place += i % n * dims[dim].stride;
    i /= n;
  }
  return place;
}

void move_elements(
    Layout to,
    Layout from,
    const ArrayDim* shape,
    s::uint32_t rank,
    s::uint64_t size)
{
  if (size == 0) return;
  Layout arrays[2] = {to, from};
  Rows rows;
  rows.open(arrays, shape, rank);
  do {
    copy_row(Layout{rows.start(arrays[0]), nullptr, arrays[0].step},
             Layout{rows.start(arrays[1]), nullptr, arrays[1].step},
             rows.count, size);
  } while (rows.next());
}

bool stores_apart(
    const Layout& to,
    s::uint64_t to_size,
    const Layout& from,
    s::uint64_t size,
    const ArrayDim* shape,
    s::uint32_t rank)
{
  // The bytes that the elements along the first dimensions take, of none of
  // these to begin with: before the address of the first element and from it
  // on.
  struct Bytes {
    s::uint64_t before = 0;
    s::uint64_t after;
  };
  Bytes a{.after = to_size};
  Bytes b{.after = size};
  auto add = [](Bytes& bytes, s::uint64_t stride, s::uint64_t n) {
    bool back = static_cast<s::int64_t>(stride) < 0;
    (back ? bytes.before : bytes.after) += magnitude(stride) * (n - 1);
  };
  // The dimensions from one on repeat them at multiples of its step.
  s::uint64_t steps[MAX_RANK + 1] = {};
  bool same = to_size == size;
  bool forward = true;
  bool backward = true;
  for (s::uint32_t i = rank; i-- > 0;) {
    s::uint64_t p = to.dims[i].stride;
    s::uint64_t q = from.dims[i].stride;
    steps[i] = steps[i + 1];
    if (shape[i].declared() == 1) continue;
    steps[i] = s::gcd(steps[i], s::gcd(magnitude(p), magnitude(q)));
    same = same and p == q;
    forward = forward and static_cast<s::int64_t>(p) > 0;
    backward = backward and static_cast<s::int64_t>(p) < 0;
  }
  // Both go the same way at the same distance: only an element that is behind
  // is changed before it is read.
  if (same and (to.address == from.address or
                (forward and from.address > to.address) or
                (backward and from.address < to.address)))
    return true;
  for (s::uint32_t i = 0; i <= rank; ++i) {
    s::uint64_t from_begin = from.address - b.before;
    s::uint64_t to_begin = to.address - a.before;
    if (i == rank) {
      if (from_begin >= to.address + a.after or
          to_begin >= from.address + b.after)
        return true;
      break;
    }
    if (s::uint64_t step = steps[i]; step != 0) {
      // the distance from an element of to up to the next one of from
      s::uint64_t distance = from_begin >= to_begin
          ? (from_begin - to_begin) % step
          : (step - (to_begin - from_begin) % step) % step;
      if (distance >= a.before + a.after and
          step - distance >= b.before + b.after)
        return true;
    }
    add(a, to.dims[i].stride, shape[i].declared());
    add(b, from.dims[i].stride, shape[i].declared());
  }
  return false;
}

} // namespace f77i
