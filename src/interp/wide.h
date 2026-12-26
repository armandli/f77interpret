#ifndef F77INTERPRET_INTERP_WIDE_H
#define F77INTERPRET_INTERP_WIDE_H

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <bit>

#include <alias.h>

namespace f77i {

__extension__ typedef __int128 Int128;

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

// value * 2**exponent for intermediate results of any size: value.hi is 0 or
// of a magnitude in [1, 2). The exponent has room for a power of a REAL*8
// number to any INTEGER*8: about 2**74.
struct Scaled {
  Wide value;
  Int128 exponent;
};

inline Wide scaled_by(Wide w, int n) {
  return {s::scalbn(w.hi, n), s::scalbn(w.lo, n)};
}

// w * 2**n, w finite
inline Scaled make_scaled(Wide w, Int128 n = 0) {
  if (w.hi == 0) return {w, 0};
  int k = s::ilogb(w.hi);
  return {scaled_by(w, -k), n + k};
}

// Gives a and b one exponent and returns it. A value too small to add to the
// other's bits only keeps its sign.
inline Int128 align(Scaled& a, Scaled& b) {
  if (a.value.hi == 0) return b.exponent;
  if (b.value.hi == 0) return a.exponent;
  Int128 n = s::max(a.exponent, b.exponent);
  for (Scaled* x : {&a, &b})
    x->value = scaled_by(
        x->value, static_cast<int>(s::max<Int128>(x->exponent - n, -300)));
  return n;
}

inline Scaled operator+(Scaled a, Scaled b) {
  Int128 n = align(a, b);
  return make_scaled(a.value + b.value, n);
}

inline Scaled operator-(Scaled a) { return {-a.value, a.exponent}; }

inline Scaled operator*(Scaled a, Scaled b) {
  return make_scaled(a.value * b.value, a.exponent + b.exponent);
}

// b is not 0
inline Scaled operator/(Scaled a, Scaled b) {
  return make_scaled(a.value / b.value, a.exponent - b.exponent);
}

inline double rounded(Scaled v, s::size_t size) {
  // far outside the range of REAL*8
  constexpr Int128 LIMIT = 10000;
  return rounded(v.value, size,
                 static_cast<int>(s::clamp(v.exponent, -LIMIT, LIMIT)));
}

template <typename T>
struct ComplexOf {
  T re;
  T im;

  friend ComplexOf operator+(ComplexOf a, ComplexOf b) {
    return {a.re + b.re, a.im + b.im};
  }
  friend ComplexOf operator*(ComplexOf a, ComplexOf b) {
    return {a.re * b.re + -(a.im * b.im), a.re * b.im + a.im * b.re};
  }
  friend ComplexOf operator/(ComplexOf a, ComplexOf b) {
    T norm = b.re * b.re + b.im * b.im;
    ComplexOf n = a * ComplexOf{b.re, -b.im};
    return {n.re / norm, n.im / norm};
  }
};

using WideComplex = ComplexOf<Wide>;
using ScaledComplex = ComplexOf<Scaled>;

} // namespace f77i

#endif // F77INTERPRET_INTERP_WIDE_H
