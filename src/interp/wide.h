#ifndef F77INTERPRET_INTERP_WIDE_H
#define F77INTERPRET_INTERP_WIDE_H

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <bit>

#include <alias.h>

namespace f77i {

// Arithmetic of twice the precision of REAL*8 for the values of constant
// expressions, which gfortran rounds correctly (ADR-047, ADR-050).

// An unevaluated sum of two doubles, about 106 bits: enough to round the
// result of a few operations correctly. A zero keeps its sign.
struct Wide {
  double hi;
  double lo;
};

inline Wide two_sum(double a, double b) {
  double sum = a + b;
  double part = sum - a;
  return {sum, (a - (sum - part)) + (b - part)};
}

inline Wide operator+(Wide a, Wide b) {
  if (a.hi == 0 and b.hi == 0) return {a.hi + b.hi, 0};
  Wide high = two_sum(a.hi, b.hi);
  Wide low = two_sum(a.lo, b.lo);
  high = two_sum(high.hi, high.lo + low.hi);
  return two_sum(high.hi, high.lo + low.lo);
}

inline Wide operator-(Wide a) { return {-a.hi, -a.lo}; }

inline Wide operator*(Wide a, Wide b) {
  double product = a.hi * b.hi;
  if (product == 0) return {product, 0};
  double error = s::fma(a.hi, b.hi, -product);
  return two_sum(product, error + (a.hi * b.lo + a.lo * b.hi));
}

inline Wide operator/(Wide a, Wide b) {
  double q1 = a.hi / b.hi;
  if (q1 == 0) return {q1, 0};
  Wide rest = a + -(Wide{q1, 0} * b);
  double q2 = rest.hi / b.hi;
  rest = rest + -(Wide{q2, 0} * b);
  return two_sum(q1, q2) + Wide{rest.hi / b.hi, 0};
}

// A constant that is too small becomes 0 without its sign (gfortran).
inline double to_single(double v) {
  auto single = static_cast<double>(static_cast<float>(v));
  return single == 0 and v != 0 ? 0 : single;
}

// w * 2**n rounded to size bytes. As in gfortran a value below the smallest
// normal one is rounded twice, first to all bits of the mantissa. For REAL*4
// the double nearest to w is made odd first when it is not exact, so that it
// is not mistaken for a tie.
inline double rounded(Wide w, s::size_t size, int n = 0) {
  double v = w.hi;
  if (size == 8 or v == 0 or not s::isfinite(v)) return s::scalbn(v, n);
  if (w.lo != 0 and s::bit_cast<s::uint64_t>(v) % 2 == 0)
    v = s::nextafter(v, w.lo > 0 ? HUGE_VAL : -HUGE_VAL);
  int exponent = s::ilogb(v);
  double mantissa = static_cast<float>(s::scalbn(v, -exponent));
  return to_single(s::scalbn(mantissa, exponent + n));
}

struct WideComplex {
  Wide re;
  Wide im;
};

inline WideComplex operator*(WideComplex a, WideComplex b) {
  return {a.re * b.re + -(a.im * b.im), a.re * b.im + a.im * b.re};
}

inline WideComplex operator/(WideComplex a, WideComplex b) {
  Wide norm = b.re * b.re + b.im * b.im;
  WideComplex n = a * WideComplex{b.re, -b.im};
  return {n.re / norm, n.im / norm};
}

} // namespace f77i

#endif // F77INTERPRET_INTERP_WIDE_H
