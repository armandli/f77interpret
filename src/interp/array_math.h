#ifndef F77INTERPRET_INTERP_ARRAY_MATH_H
#define F77INTERPRET_INTERP_ARRAY_MATH_H

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <type_traits>

#include <alias.h>
#include <arith.h>

namespace f77i {

// Sums of products in the steps of libgfortran's compiled code, which fuses a
// product and a sum to one rounding: MATMUL, NORM2 and PRODUCT along a
// dimension (ADR-060). The order of the steps and the operands that are fused
// decide the last bits, so all of them are written out here.

// An argument of MATMUL: the bytes between elements in the two directions. A
// vector is one row or one column.
struct Factor {
  template <typename T>
  T at(s::size_t i, s::size_t j) const {
    return load_as<T>(data + static_cast<s::ptrdiff_t>(i) * row +
                      static_cast<s::ptrdiff_t>(j) * column);
  }

  const unsigned char* data;
  s::ptrdiff_t row;           // to the next row
  s::ptrdiff_t column;
  bool vector;
};

struct Fused {
  // How one element of a product is summed up.
  struct Steps {
    s::size_t least;          // products for which lanes are used
    bool fused;               // the products after the lanes; for REAL
    bool swapped;             // the first product of an imaginary part; for
                              // COMPLEX
  };

  // the elements a SIMD register of 16 bytes has
  template <typename T>
  static constexpr s::size_t LANES = 16 / sizeof(T);
  static constexpr s::size_t NEVER = SIZE_MAX;

  template <typename T>
  static T add_lanes(T sum, const T* v) {
    if constexpr (LANES<T> == 2) return sum + (v[0] + v[1]);
    else return sum + ((v[0] + v[1]) + (v[2] + v[3]));
  }

  // sum and the products of row i of a and column j of b from first on
  template <typename T>
  static T dot(
      T sum,
      const Factor& a,
      const Factor& b,
      s::size_t i,
      s::size_t j,
      s::size_t first,
      s::size_t count,
      Steps steps)
  {
    s::size_t l = first;
    s::size_t end = first + count;
    if (count >= steps.least) {
      T v[LANES<T>] = {};
      for (; l + LANES<T> <= end; l += LANES<T>)
        for (s::size_t lane = 0; lane < LANES<T>; ++lane)
          v[lane] = s::fma(a.at<T>(i, l + lane), b.at<T>(l + lane, j), v[lane]);
      sum = add_lanes(sum, v);
    }
    for (; l < end; ++l) {
      T x = a.at<T>(i, l);
      T y = b.at<T>(l, j);
      sum = steps.fused ? s::fma(x, y, sum) : sum + x * y;
    }
    return sum;
  }

  template <typename T>
  static T add_real(T sum, Complex<T> x, Complex<T> y) {
    return s::fma(-x.im, y.im, s::fma(x.re, y.re, sum));
  }
  template <typename T>
  static T add_imaginary(T sum, Complex<T> x, Complex<T> y, bool im_first) {
    return im_first ? s::fma(x.re, y.im, s::fma(x.im, y.re, sum))
                    : s::fma(x.im, y.re, s::fma(x.re, y.im, sum));
  }

  template <typename T>
  static Complex<T> dot(
      Complex<T> sum,
      const Factor& a,
      const Factor& b,
      s::size_t i,
      s::size_t j,
      s::size_t first,
      s::size_t count,
      Steps steps)
  {
    s::size_t l = first;
    s::size_t end = first + count;
    if (count >= steps.least) {
      T re[LANES<T>] = {};
      T im[LANES<T>] = {};
      for (; l + LANES<T> <= end; l += LANES<T>)
        for (s::size_t lane = 0; lane < LANES<T>; ++lane) {
          auto x = a.at<Complex<T>>(i, l + lane);
          auto y = b.at<Complex<T>>(l + lane, j);
          re[lane] = add_real(re[lane], x, y);
          im[lane] = add_imaginary(im[lane], x, y, not steps.swapped);
        }
      sum = {add_lanes(sum.re, re), add_lanes(sum.im, im)};
    }
    for (; l < end; ++l) {
      auto x = a.at<Complex<T>>(i, l);
      auto y = b.at<Complex<T>>(l, j);
      sum = {add_real(sum.re, x, y),
             add_imaginary(sum.im, x, y, steps.swapped)};
    }
    return sum;
  }

  // A step of the loops that add column after column of a; few of them are
  // unrolled for up to 3 rows.
  template <typename T>
  static T add(T sum, T x, T y, bool) { return s::fma(x, y, sum); }
  template <typename T>
  static Complex<T> add(Complex<T> sum, Complex<T> x, Complex<T> y, bool few) {
    if (few)
      return {add_real(sum.re, x, y), add_imaginary(sum.im, x, y, false)};
    if constexpr (sizeof(T) == 4)
      return {s::fma(x.re, y.re, sum.re) - x.im * y.im,
              s::fma(x.im, y.re, sum.im) + x.re * y.im};
    else
      return {add_real(sum.re, x, y), add_imaginary(sum.im, x, y, true)};
  }

  // The steps of element i of m, j of n where the library unrolls by 4.
  template <typename T>
  static Steps block_steps(
      s::size_t i,
      s::size_t j,
      s::size_t m,
      s::size_t n)
  {
    constexpr bool REAL = s::is_floating_point_v<T>;
    constexpr bool WIDE = sizeof(T) == (REAL ? 8 : 16);
    bool rows = i < m / 4 * 4;
    bool columns = j < n / 4 * 4;
    Steps steps{WIDE ? 2 : 4, true, false};
    if (REAL and rows and columns) steps.least = 5;
    else if (WIDE and (rows or columns)) steps.least = REAL ? 4 : 3;
    if (REAL and not WIDE) steps.fused = not rows or columns;
    steps.swapped = rows and (i % 4 >= 2 or
                              (i % 4 == 1 and (j % 4 == 0 or not columns)));
    return steps;
  }

  // The products of a, m by k, and b, k by n; store(i + j * m, value) for each
  // element.
  template <typename T, typename Store>
  static void multiply(
      const Factor& a,
      const Factor& b,
      s::size_t m,
      s::size_t k,
      s::size_t n,
      Store store)
  {
    constexpr s::size_t BLOCK = 256;
    constexpr bool WIDE = sizeof(T) == (s::is_floating_point_v<T> ? 8 : 16);
    constexpr auto SIZE = static_cast<s::ptrdiff_t>(sizeof(T));
    bool dense_a = a.vector or a.row == SIZE;
    bool dense_b = b.row == SIZE;
    bool dense_rows = a.vector or a.column == SIZE;
    for (s::size_t j = 0; j < n; ++j)
      for (s::size_t i = 0; i < m; ++i) {
        T sum{};
        if (dense_a and dense_b and not b.vector) {
          for (s::size_t l = 0; l < k; l += BLOCK) {
            s::size_t count = s::min(BLOCK, k - l);
            sum = dot(sum, a, b, i, j, l, count, block_steps<T>(i, j, m, n));
          }
        } else if (dense_rows and dense_b) {
          sum = dot(sum, a, b, i, j, 0, k, Steps{WIDE ? 2U : 4U, true, false});
        } else if (not a.vector and a.row < a.column) {
          for (s::size_t l = 0; l < k; ++l)
            sum = add(sum, a.at<T>(i, l), b.at<T>(l, j), m <= 3);
        } else {
          sum = dot(sum, a, b, i, j, 0, k, Steps{NEVER, true, false});
        }
        store(i + j * m, sum);
      }
  }

  // NORM2 of count elements, value(i) each.
  template <typename T, typename Value>
  static T norm(s::size_t count, Value value) {
    T scale = 1;
    T sum = 0;
    for (s::size_t i = 0; i < count; ++i) {
      T size = s::fabs(value(i));
      if (size == 0) continue;
      if (size > scale) {
        T ratio = scale / size;
        sum = s::fma(ratio * sum, ratio, T{1});
        scale = size;
      } else {
        T ratio = size / scale;
        sum = s::fma(ratio, ratio, sum);
      }
    }
    return s::sqrt(sum) * scale;
  }

  template <typename T>
  static Complex<T> times(Complex<T> a, Complex<T> b) {
    return {s::fma(b.re, a.re, -(b.im * a.im)),
            s::fma(b.re, a.im, b.im * a.re)};
  }
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_ARRAY_MATH_H
