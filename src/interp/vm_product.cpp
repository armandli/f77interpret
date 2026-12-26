#include <vm.h>

#include <cstring>

#include <algorithm>
#include <numeric>

#include <arith.h>
#include <array_math.h>
#include <product_errors.h>
#include <typing.h>

// Intrinsic functions whose value is an array (ADR-060). Every array but the
// arguments of MATMUL has its elements one after the other, so that a line
// along a dimension is a run of blocks: what is before the dimension makes a
// block, what is after it repeats the run.

namespace f77i {

// The elements of an array, or a scalar as an array of one.
struct VM::View {
  const unsigned char* at(s::uint64_t i) const { return data + i * size; }

  const unsigned char* data;
  s::uint64_t count;
  const ArrayDim* dims;
  s::uint32_t size;
  s::uint32_t rank;
};

namespace {

// An element of another length is cut, or gets blanks.
void put_element(
    unsigned char* to,
    s::size_t size,
    const unsigned char* from,
    s::size_t length)
{
  s::size_t kept = s::min(size, length);
  s::memcpy(to, from, kept);
  if (kept < size) s::memset(to + kept, ' ', size - kept);
}

// What the native of a reduction takes.
struct Values {
  const unsigned char* data;
  s::uint64_t count;
  s::uint64_t size;             // of an element
  const unsigned char* mask;    // of MAXLOC and MINLOC: a flag for each
                                // element, or null
  Slot back;                    // of these and FINDLOC
  bool text;
};

// Puts the arguments of the native of f at at, which has room for 6 slots.
void put_values(Slot* at, IF f, const Values& values) {
  *at++ = reinterpret_cast<s::uintptr_t>(values.data);
  *at++ = values.count;
  if (values.text) *at++ = values.size;
  if (f == IF::MAXLOC or f == IF::MINLOC) {
    *at++ = reinterpret_cast<s::uintptr_t>(values.mask);
    *at++ = values.mask == nullptr ? 0 : values.count;
  }
  if (is_location(f)) *at = values.back;
}

// The value a native has left at at.
void put_value(
    unsigned char* to,
    s::size_t size,
    FunType type,
    const Slot* at)
{
  switch (type.type) {
  case TY::CHARACTER:
    put_element(to, size, bytes_at(at[0]), static_cast<s::size_t>(at[1]));

  break; case TY::REAL:
    store_as(to, slot_r4(at[0]));

  break; case TY::DOUBLE:
    store_as(to, slot_r8(at[0]));

  break; case TY::COMPLEX:
    store_as(to, at[0]);
    if (size == 16) store_as(to + 8, at[1]);

  break; default:
    store_int(to, size, slot_int(at[0]));
  }
}

s::int64_t integer_at(const unsigned char* p) { return load_as<s::int64_t>(p); }

struct Lines {
  s::uint64_t block = 1;      // elements before the dimension
  s::uint64_t length = 0;     // of a line
  s::uint64_t runs = 1;
};

// The lines of an array whose dimensions other than dim are not empty.
Lines lines_along(s::span<const ArrayDim> dims, s::size_t dim) {
  Lines lines{.length = dims[dim].declared()};
  for (s::size_t i = 0; i < dims.size(); ++i)
    if (i != dim)
      (i < dim ? lines.block : lines.runs) *= dims[i].declared();
  return lines;
}

template <typename T>
void multiply_as(
    const Factor& a,
    const Factor& b,
    s::size_t m,
    s::size_t k,
    s::size_t n,
    unsigned char* to)
{
  if constexpr (s::is_integral_v<T>) {
    for (s::size_t j = 0; j < n; ++j)
      for (s::size_t i = 0; i < m; ++i) {
        s::int64_t sum = 0;
        for (s::size_t l = 0; l < k; ++l)
          sum = wrap_add(sum, wrap_mul(a.at<T>(i, l), b.at<T>(l, j)));
        store_int(to + (i + j * m) * sizeof(T), sizeof(T), sum);
      }
  } else {
    Fused::multiply<T>(a, b, m, k, n, [to](s::size_t i, T value) {
      store_as(to + i * sizeof(T), value);
    });
  }
}

// NORM2, or PRODUCT of COMPLEX values, as libgfortran computes them
void reduce_fused(
    IF f,
    FunType type,
    const unsigned char* line,
    s::uint64_t count,
    Slot* at)
{
  auto run = [&]<typename Real>(Real) {
    if (f == IF::NORM2) {
      at[0] = to_slot(Fused::norm<Real>(count, [line](s::size_t i) {
        return load_as<Real>(line + i * sizeof(Real));
      }));
      return;
    }
    using Value = Complex<Real>;
    Value product{1, 0};
    for (s::uint64_t i = 0; i < count; ++i)
      product = Fused::times(product, load_as<Value>(line + i * sizeof(Value)));
    if constexpr (sizeof(Real) == 4) {
      at[0] = to_slot(product);
    } else {
      at[0] = to_slot(product.re);
      at[1] = to_slot(product.im);
    }
  };
  if (type.size == (f == IF::NORM2 ? 4 : 8)) run(float{});
  else run(double{});
}

} // namespace

VM::View VM::view(const s::uint32_t* ip, s::uint32_t index) const {
  if (index == NO_ARRAY) return View{nullptr, 0, nullptr, 0, 0};
  Slot data[2];
  put_array(ip, index, data);
  const Array& array = mArrays[index];
  return View{bytes_at(data[0]), data[1], array.dims, array.size, array.rank};
}

// The scalar that the Ref in the slots at at stands for.
VM::View VM::ref_view(const Slot* at) {
  Ref ref;
  s::memcpy(&ref, at, sizeof ref);
  return View{bytes_at(ref.address), 1, nullptr, ref.length, 0};
}

unsigned char* VM::open_product(
    const s::uint32_t* ip,
    s::span<const s::uint64_t> extents,
    s::uint64_t size)
{
  s::uint64_t count = 1;
  bool empty = s::ranges::find(extents, 0U) != extents.end();
  for (s::uint64_t extent : extents)
    if (empty) count = 0;
    // more elements than any memory has
    else if (__builtin_mul_overflow(count, extent, &count)) count = UINT64_MAX;
  // of texts without characters too
  if (count > UINT32_MAX) size = s::max<s::uint64_t>(size, 1);
  make_temporary(ip, ip[1], extents, count, size);
  return bytes_at(mArrays[ip[1]].address);
}

s::uint32_t VM::line_dimension(
    const s::uint32_t* ip,
    s::int64_t dim,
    s::uint32_t rank) const
{
  if (dim < 1 or dim > rank)
    fail(ip, no_dimension(static_cast<IF>(ip[0]), dim));
  return static_cast<s::uint32_t>(dim - 1);
}

// The array other, called what, has an element for each line of array along
// dim.
void VM::check_lines(
    const s::uint32_t* ip,
    const View& array,
    const View& other,
    s::uint32_t dim,
    s::string_view what) const
{
  for (s::uint32_t i = 0, j = 0; i < array.rank; ++i) {
    if (i == dim) continue;
    s::uint64_t m = array.dims[i].declared();
    s::uint64_t n = other.dims[j++].declared();
    if (m != n) fail(ip, line_mismatch(static_cast<IF>(ip[0]), what, j, n, m));
  }
}

void VM::produce(const s::uint32_t* ip, const Slot* at) {
  auto f = static_cast<IF>(ip[0]);
  mNativeIp = ip;
  switch (f) {
  case IF::MATMUL:
    return multiply(ip);

  case IF::RESHAPE:
    return reshape(ip);

  case IF::TRANSPOSE:
    return transpose(ip);

  case IF::SPREAD:
    return spread(ip, at);

  case IF::PACK:
    return pack(ip, at);

  case IF::UNPACK:
    return unpack(ip, at);

  case IF::CSHIFT: case IF::EOSHIFT:
    return shift(ip, at);

  case IF::SHAPE: case IF::LBOUND: case IF::UBOUND:
    return put_bounds(ip);

  case IF::TRANSFER:
    return transfer(ip, at);

  default:
    if (is_location(f) and at[0] == 0) return locate(ip, at);
    return reduce(ip, at);
  }
}

// Each element of a MATMUL of INTEGERs in a constant expression fits.
void VM::check_products(
    const s::uint32_t* ip,
    const Factor& a,
    const Factor& b,
    s::size_t m,
    s::size_t k,
    s::size_t n,
    s::size_t size) const
{
  auto at = [size](const Factor& factor, s::size_t i, s::size_t j) {
    return Int128{load_int(
        factor.data + static_cast<s::ptrdiff_t>(i) * factor.row +
            static_cast<s::ptrdiff_t>(j) * factor.column,
        size)};
  };
  for (s::size_t j = 0; j < n; ++j)
    for (s::size_t i = 0; i < m; ++i) {
      ExactSum sum;
      for (s::size_t l = 0; l < k; ++l)
        sum.add(at(a, i, l) * at(b, l, j));
      if (not fits_integer(sum.value(), size)) fail(ip, range_error(size));
    }
}

void VM::multiply(const s::uint32_t* ip) {
  auto factor = [&](s::uint32_t index, bool transposed, bool column) {
    // sections need not be dense here
    Layout array = layout(ip, index);
    const unsigned char* data = bytes_at(array.address);
    s::ptrdiff_t steps[2] = {static_cast<s::ptrdiff_t>(mArrays[index].size)};
    if (mArrays[index].strided) {
      for (s::uint32_t i = 0; i < mArrays[index].rank; ++i)
        steps[i] = slot_int(array.dims[i].stride);
    } else if (mArrays[index].rank == 2) {
      steps[1] = steps[0] *
                 static_cast<s::ptrdiff_t>(array.dims[0].declared());
    }
    if (mArrays[index].rank == 1)
      return column ? Factor{data, steps[0], 0, true}
                    : Factor{data, 0, steps[0], true};
    if (transposed) s::swap(steps[0], steps[1]);
    return Factor{data, steps[0], steps[1], false};
  };
  // the extent of an argument in direction i, 0 for that of the rows
  auto extent = [&](s::uint32_t index, bool transposed, s::uint32_t i) {
    return static_cast<s::size_t>(
        mArrays[index].dims[transposed ? 1 - i : i].declared());
  };
  bool turned_a = (ip[3] & PRODUCE_TRANSPOSED_A) != 0;
  bool turned_b = (ip[3] & PRODUCE_TRANSPOSED_B) != 0;
  Factor a = factor(ip[4], turned_a, false);
  Factor b = factor(ip[5], turned_b, true);
  s::uint64_t extents[2];
  s::size_t rank = 0;
  if (not a.vector) extents[rank++] = extent(ip[4], turned_a, 0);
  if (not b.vector) extents[rank++] = extent(ip[5], turned_b, 1);
  s::size_t k = extent(ip[4], turned_a, a.vector ? 0 : 1);
  s::size_t other = extent(ip[5], turned_b, 0);
  if (k != other) fail(ip, factor_mismatch(k, other));
  FunType type = mChunk.arrays[ip[1]].type;
  unsigned char* to =
      open_product(ip, s::span(extents, rank), mArrays[ip[1]].size);
  if (mArrays[ip[1]].count == 0) return;
  s::size_t m = a.vector ? 1 : extents[0];
  s::size_t n = b.vector ? 1 : extents[rank - 1];
  if (type.type == TY::LOGICAL) {
    for (s::size_t j = 0; j < n; ++j)
      for (s::size_t i = 0; i < m; ++i) {
        bool any = false;
        for (s::size_t l = 0; l < k and not any; ++l)
          any = a.at<s::int8_t>(i, l) != 0 and b.at<s::int8_t>(l, j) != 0;
        store_int(to + (i + j * m) * type.size, type.size, any ? 1 : 0);
      }
    return;
  }
  if (mExact and type.type == TY::INTEGER)
    check_products(ip, a, b, m, k, n, type.size);
  auto run = [&]<typename T>(T) { multiply_as<T>(a, b, m, k, n, to); };
  if (type.type == TY::REAL) return run(float{});
  if (type.type == TY::DOUBLE) return run(double{});
  if (type.type == TY::COMPLEX)
    return type.size == 8 ? run(Complex<float>{}) : run(Complex<double>{});
  switch (type.size) {
  case 1:  return run(s::int8_t{});
  case 2:  return run(s::int16_t{});
  case 4:  return run(s::int32_t{});
  default: return run(s::int64_t{});
  }
}

void VM::reshape(const s::uint32_t* ip) {
  View source = view(ip, ip[4]);
  View shape = view(ip, ip[5]);
  View pad = view(ip, ip[6]);
  View order = view(ip, ip[7]);
  auto rank = static_cast<s::uint32_t>(shape.count);
  s::uint64_t extents[MAX_RANK];
  for (s::uint32_t i = 0; i < rank; ++i)
    // gfortran takes a negative extent for 0
    extents[i] = static_cast<s::uint64_t>(
        s::max<s::int64_t>(integer_at(shape.at(i)), 0));
  // the dimensions of the result by how fast their subscripts vary
  s::uint32_t dims[MAX_RANK];
  s::iota(dims, dims + rank, 0U);
  if (order.data != nullptr) {
    s::uint32_t seen = 0;
    bool fits = order.count == rank;
    for (s::uint32_t i = 0; fits and i < rank; ++i) {
      s::int64_t dim = integer_at(order.at(i));
      fits = dim >= 1 and dim <= rank and (seen >> (dim - 1) & 1) == 0;
      if (not fits) break;
      dims[i] = static_cast<s::uint32_t>(dim - 1);
      seen |= 1U << dims[i];
    }
    if (not fits)
      fail(ip, "ORDER of RESHAPE must have the numbers from 1 to " +
           s::to_string(rank) + ", each of them once");
  }
  unsigned char* to = open_product(ip, s::span(extents, rank), source.size);
  s::uint64_t count = mArrays[ip[1]].count;
  if (count > source.count and pad.count == 0)
    fail(ip, "SOURCE of RESHAPE has " + s::to_string(source.count) +
         " elements, " + s::to_string(count) +
         " are needed and there is no PAD");
  s::uint64_t given = s::min(count, source.count);
  if (s::is_sorted(dims, dims + rank)) {
    if (given != 0) s::memcpy(to, source.data, given * source.size);
    for (s::uint64_t i = given; i < count; ++i)
      put_element(to + i * source.size, source.size,
                  pad.at((i - given) % pad.count), pad.size);
    return;
  }
  s::uint64_t steps[MAX_RANK];
  s::uint64_t next[MAX_RANK] = {};
  for (s::uint32_t i = 0; i < rank; ++i)
    steps[i] = mArrays[ip[1]].dims[dims[i]].stride;
  unsigned char* element = to;
  for (s::uint64_t i = 0; i < count; ++i) {
    if (i < given) s::memcpy(element, source.at(i), source.size);
    else put_element(element, source.size, pad.at((i - given) % pad.count),
                     pad.size);
    for (s::uint32_t d = 0; d < rank; ++d) {
      element += steps[d];
      if (++next[d] < extents[dims[d]]) break;
      element -= steps[d] * next[d];
      next[d] = 0;
    }
  }
}

void VM::transpose(const s::uint32_t* ip) {
  View a = view(ip, ip[4]);
  s::uint64_t extents[2] = {a.dims[1].declared(), a.dims[0].declared()};
  unsigned char* to = open_product(ip, extents, a.size);
  if (a.count == 0) return;
  for (s::uint64_t j = 0; j < extents[1]; ++j)
    for (s::uint64_t i = 0; i < extents[0]; ++i, to += a.size)
      s::memcpy(to, a.at(j + i * extents[1]), a.size);
}

void VM::spread(const s::uint32_t* ip, const Slot* at) {
  View source = ip[4] == NO_ARRAY ? ref_view(at) : view(ip, ip[4]);
  s::uint32_t dim = line_dimension(ip, slot_int(at[2]), source.rank + 1);
  auto copies =
      static_cast<s::uint64_t>(s::max<s::int64_t>(slot_int(at[3]), 0));
  s::uint64_t extents[MAX_RANK];
  for (s::uint32_t i = 0; i <= source.rank; ++i)
    extents[i] = i < dim ? source.dims[i].declared()
               : i == dim ? copies : source.dims[i - 1].declared();
  unsigned char* to =
      open_product(ip, s::span(extents, source.rank + 1), source.size);
  const Array& target = mArrays[ip[1]];
  if (target.count == 0) return;
  Lines lines = lines_along(s::span(target.dims, target.rank), dim);
  s::uint64_t bytes = lines.block * source.size;
  for (s::uint64_t run = 0; run < lines.runs; ++run)
    for (s::uint64_t i = 0; i < copies; ++i, to += bytes)
      s::memcpy(to, source.at(run * lines.block), bytes);
}

void VM::pack(const s::uint32_t* ip, const Slot* at) {
  View array = view(ip, ip[4]);
  View mask = view(ip, ip[5]);
  View vector = view(ip, ip[6]);
  bool masked = ip[5] != NO_ARRAY;
  if (masked) check_shapes(ip, ip[4], ip[5]);
  s::uint64_t found = 0;
  if (not masked) found = at[0] != 0 ? array.count : 0;
  else for (s::uint64_t i = 0; i < mask.count; ++i)
    found += *mask.at(i) != 0 ? 1 : 0;
  s::uint64_t extent = found;
  if (ip[6] != NO_ARRAY) {
    extent = vector.count;
    if (extent < found)
      fail(ip, too_few_elements(IF::PACK, vector.count, found));
  }
  unsigned char* to = open_product(ip, s::span(&extent, 1), array.size);
  if (not masked) {
    if (found != 0) s::memcpy(to, array.data, found * array.size);
    to += found * array.size;
  } else {
    for (s::uint64_t i = 0; i < mask.count; ++i) {
      if (*mask.at(i) == 0) continue;
      s::memcpy(to, array.at(i), array.size);
      to += array.size;
    }
  }
  for (s::uint64_t i = found; i < extent; ++i, to += array.size)
    put_element(to, array.size, vector.at(i), vector.size);
}

void VM::unpack(const s::uint32_t* ip, const Slot* at) {
  View vector = view(ip, ip[4]);
  View mask = view(ip, ip[5]);
  bool scalar = ip[6] == NO_ARRAY;
  View field = scalar ? ref_view(at) : view(ip, ip[6]);
  if (not scalar) check_shapes(ip, ip[5], ip[6]);
  s::uint64_t wanted = 0;
  for (s::uint64_t i = 0; i < mask.count; ++i)
    wanted += *mask.at(i) != 0 ? 1 : 0;
  if (wanted > vector.count)
    fail(ip, too_few_elements(IF::UNPACK, vector.count, wanted));
  s::uint64_t extents[MAX_RANK];
  for (s::uint32_t i = 0; i < mask.rank; ++i)
    extents[i] = mask.dims[i].declared();
  unsigned char* to =
      open_product(ip, s::span(extents, mask.rank), vector.size);
  s::uint64_t used = 0;
  for (s::uint64_t i = 0; i < mask.count; ++i, to += vector.size)
    if (*mask.at(i) != 0)
      s::memcpy(to, vector.at(used++), vector.size);
    else
      put_element(to, vector.size, field.at(scalar ? 0 : i), field.size);
}

// CSHIFT and EOSHIFT
void VM::shift(const s::uint32_t* ip, const Slot* at) {
  bool ends = static_cast<IF>(ip[0]) == IF::EOSHIFT;
  View array = view(ip, ip[4]);
  View shifts = view(ip, ip[5]);
  View boundary = view(ip, ip[6]);
  s::uint32_t dim = line_dimension(ip, slot_int(at[ends ? 3 : 1]), array.rank);
  if (ip[5] != NO_ARRAY) check_lines(ip, array, shifts, dim, "SHIFT");
  if (ip[6] != NO_ARRAY) check_lines(ip, array, boundary, dim, "BOUNDARY");
  // none: the address is 0
  else if (ends and at[1] != 0) boundary = ref_view(at + 1);
  s::uint64_t extents[MAX_RANK];
  for (s::uint32_t i = 0; i < array.rank; ++i)
    extents[i] = array.dims[i].declared();
  s::size_t size = array.size;
  unsigned char* to = open_product(ip, s::span(extents, array.rank), size);
  if (array.count == 0) return;
  Lines lines = lines_along(s::span(array.dims, array.rank), dim);
  // lines that shift by the same number are copied together
  s::uint64_t width = ip[5] == NO_ARRAY ? lines.block : 1;
  // elements [i, i + count) of the lines from first on get those from from on
  auto copy = [&](s::uint64_t first, s::uint64_t i, s::uint64_t from,
                  s::uint64_t count) {
    s::uint64_t step = lines.block * size;
    if (width == lines.block) {
      if (count != 0)
        s::memcpy(to + first * size + i * step, array.at(first) + from * step,
                  count * step);
      return;
    }
    for (s::uint64_t j = 0; j < count; ++j)
      s::memcpy(to + first * size + (i + j) * step,
                array.at(first) + (from + j) * step, width * size);
  };
  bool text = mArrays[ip[1]].text;
  auto fill = [&](s::uint64_t first, s::uint64_t line, s::uint64_t i,
                  s::uint64_t count) {
    for (s::uint64_t j = i; j < i + count; ++j)
      for (s::uint64_t w = 0; w < width; ++w) {
        unsigned char* element = to + (first + w + j * lines.block) * size;
        if (boundary.data == nullptr)
          s::memset(element, text ? ' ' : 0, size);
        else
          put_element(element, size,
                      boundary.at(ip[6] == NO_ARRAY ? 0 : line + w),
                      boundary.size);
      }
  };
  s::uint64_t length = lines.length;
  for (s::uint64_t run = 0; run < lines.runs; ++run)
    for (s::uint64_t i = 0; i < lines.block; i += width) {
      s::uint64_t first = i + run * lines.block * length;
      s::uint64_t line = i + run * lines.block;
      s::int64_t by = ip[5] == NO_ARRAY ? slot_int(at[0])
                                        : integer_at(shifts.at(line));
      if (not ends) {
        auto n = static_cast<s::int64_t>(length);
        s::int64_t rest = wrap_mod(by, n);
        auto from = static_cast<s::uint64_t>(rest < 0 ? rest + n : rest);
        copy(first, 0, from, length - from);
        copy(first, length - from, 0, from);
        continue;
      }
      s::uint64_t amount = by < 0 ? 0 - static_cast<s::uint64_t>(by)
                                  : static_cast<s::uint64_t>(by);
      s::uint64_t gone = s::min(amount, length);
      copy(first, by < 0 ? gone : 0, by < 0 ? 0 : gone, length - gone);
      fill(first, line, by < 0 ? 0 : length - gone, gone);
    }
}

// SHAPE, and LBOUND and UBOUND of all dimensions
void VM::put_bounds(const s::uint32_t* ip) {
  auto f = static_cast<IF>(ip[0]);
  bool expression = (ip[3] & PRODUCE_EXPRESSION) != 0;
  s::uint32_t what = f == IF::LBOUND ? (expression ? BOUND_ONE : BOUND_LOWER)
                   : f == IF::SHAPE or expression ? BOUND_EXTENT : BOUND_UPPER;
  s::uint64_t rank = ip[4] == NO_ARRAY ? 0 : mArrays[ip[4]].rank;
  s::size_t size = mArrays[ip[1]].size;
  unsigned char* to = open_product(ip, s::span(&rank, 1), size);
  for (s::uint64_t i = 0; i < rank; ++i) {
    s::int64_t bound =
        array_bound(ip, ip[4], what, static_cast<s::int64_t>(i + 1));
    check_stored(ip, bound, size);
    store_int(to + i * size, size, bound);
  }
}

void VM::transfer(const s::uint32_t* ip, const Slot* at) {
  s::int64_t size = slot_int(at[0]);
  View source = ip[4] == NO_ARRAY ? ref_view(at + 1) : view(ip, ip[4]);
  s::uint64_t bytes = source.count * source.size;
  auto each = static_cast<s::uint64_t>(s::max<s::int64_t>(size, 0));
  s::uint64_t count = each == 0 ? 0 : bytes / each + (bytes % each != 0);
  if ((ip[3] & PRODUCE_SIZED) != 0) {
    s::int64_t given = slot_int(at[3]);
    if (given < 0)
      fail(ip, "SIZE of TRANSFER is " + s::to_string(given));
    count = static_cast<s::uint64_t>(given);
  }
  unsigned char* to = open_product(ip, s::span(&count, 1), each);
  s::uint64_t all = count * each;
  s::uint64_t kept = s::min(bytes, all);
  if (kept != 0) s::memcpy(to, source.data, kept);
  // the standard does not say what the others are
  if (kept < all) s::memset(to + kept, 0, all - kept);
}

// MAXLOC, MINLOC and FINDLOC in all dimensions
void VM::locate(const s::uint32_t* ip, const Slot* at) {
  View array = view(ip, ip[4]);
  View mask = view(ip, ip[5]);
  if (ip[5] != NO_ARRAY) check_shapes(ip, ip[4], ip[5]);
  s::int64_t found = 0;
  if (at[1] != 0) {
    Slot slots[6];
    put_values(slots, static_cast<IF>(ip[0]),
               Values{array.data, array.count, array.size, mask.data, at[2],
                      mArrays[ip[4]].text});
    mNatives[ip[2]].call(*this, slots);
    found = slot_int(slots[0]);
  }
  s::uint64_t rank = array.rank;
  s::size_t size = mArrays[ip[1]].size;
  unsigned char* to = open_product(ip, s::span(&rank, 1), size);
  auto left = static_cast<s::uint64_t>(found - 1);
  for (s::uint64_t i = 0; i < rank; ++i) {
    s::uint64_t extent = array.dims[i].declared();
    s::int64_t position =
        found == 0 ? 0 : static_cast<s::int64_t>(left % extent) + 1;
    if (found != 0) left /= extent;
    check_stored(ip, position, size);
    store_int(to + i * size, size, position);
  }
}

// The value of a function of an array for each line along DIM.
void VM::reduce(const s::uint32_t* ip, const Slot* at) {
  auto f = static_cast<IF>(ip[0]);
  View array = view(ip, ip[4]);
  View mask = view(ip, ip[5]);
  bool masked = ip[5] != NO_ARRAY;
  bool text = mArrays[ip[4]].text;
  s::uint32_t dim = line_dimension(ip, slot_int(at[0]), array.rank);
  if (masked) check_shapes(ip, ip[4], ip[5]);
  s::uint64_t extents[MAX_RANK];
  for (s::uint32_t i = 0, j = 0; i < array.rank; ++i)
    if (i != dim) extents[j++] = array.dims[i].declared();
  FunType type = mChunk.arrays[ip[1]].type;
  s::size_t size = text and not is_location(f) ? array.size : type.size;
  unsigned char* to = open_product(ip, s::span(extents, array.rank - 1), size);
  if (mArrays[ip[1]].count == 0) return;
  Lines lines = lines_along(s::span(array.dims, array.rank), dim);
  s::uint64_t length = at[1] != 0 ? lines.length : 0;
  bool selects = masked and not is_location(f);
  bool dense = lines.block == 1 and not selects;
  s::size_t step = array.size;
  auto buffer = reinterpret_cast<unsigned char*>(
      dense ? nullptr : temp_array(ip, length * step));
  auto flags = reinterpret_cast<unsigned char*>(
      masked ? temp_array(ip, length) : nullptr);
  const Native& native = mNatives[ip[2]];
  for (s::uint64_t run = 0; run < lines.runs; ++run)
    for (s::uint64_t i = 0; i < lines.block; ++i, to += size) {
      s::uint64_t first = i + run * lines.block * lines.length;
      const unsigned char* line = dense ? array.at(first) : buffer;
      s::uint64_t count = 0;
      for (s::uint64_t j = 0; j < (dense and not masked ? 0 : length); ++j) {
        s::uint64_t element = first + j * lines.block;
        if (masked) flags[j] = *mask.at(element);
        if (selects and flags[j] == 0) continue;
        if (not dense)
          s::memcpy(buffer + count * step, array.at(element), step);
        ++count;
      }
      if (dense) count = length;
      Slot slots[6];
      if ((ip[3] & PRODUCE_FUSED) != 0) {
        reduce_fused(f, type, line, count, slots);
      } else {
        put_values(slots, f, Values{line, count, step, flags,
                                    is_location(f) ? at[2] : 0, text});
        if (mExact) check_exact(ip, native, slots);
        native.call(*this, slots);
        if (type.type == TY::INTEGER)
          check_stored(ip, slot_int(slots[0]), size);
      }
      put_value(to, size, type, slots);
    }
}

} // namespace f77i
