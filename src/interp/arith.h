#ifndef F77INTERPRET_INTERP_ARITH_H
#define F77INTERPRET_INTERP_ARITH_H

#include <cfenv>
#include <cmath>
#include <cstdint>
#include <cstring>

#include <bit>
#include <complex>
#include <limits>
#include <string_view>
#include <type_traits>

#include <alias.h>
#include <chunk.h>

namespace f77i {

// The run-time semantics of F77 values as gfortran compiles them (ADR-047),
// shared by the VM and the constant folder. INTEGER arithmetic wraps
// around, computed unsigned.

inline s::int64_t wrap_add(s::int64_t a, s::int64_t b) {
  return static_cast<s::int64_t>(static_cast<s::uint64_t>(a) +
                                 static_cast<s::uint64_t>(b));
}

inline s::int64_t wrap_sub(s::int64_t a, s::int64_t b) {
  return static_cast<s::int64_t>(static_cast<s::uint64_t>(a) -
                                 static_cast<s::uint64_t>(b));
}

inline s::int64_t wrap_mul(s::int64_t a, s::int64_t b) {
  return static_cast<s::int64_t>(static_cast<s::uint64_t>(a) *
                                 static_cast<s::uint64_t>(b));
}

// b is not 0
inline s::int64_t wrap_div(s::int64_t a, s::int64_t b) {
  return b == -1 ? wrap_sub(0, a) : a / b;
}

// b is not 0
inline s::int64_t wrap_mod(s::int64_t a, s::int64_t b) {
  return b == -1 ? 0 : a % b;
}

// a**n; a is not 0 when n is negative
inline s::int64_t wrap_pow(s::int64_t a, s::int64_t n) {
  if (n < 0) return a == 1 ? 1 : a == -1 ? (n % 2 == 0 ? 1 : -1) : 0;
  s::int64_t result = 1;
  for (; n != 0; n >>= 1, a = wrap_mul(a, a))
    if ((n & 1) != 0) result = wrap_mul(result, a);
  return result;
}

// Iterations of a DO loop after the first one.
inline s::uint64_t iterations(
    s::int64_t first,
    s::int64_t last,
    s::int64_t step)
{
  auto from = static_cast<s::uint64_t>(first);
  auto to = static_cast<s::uint64_t>(last);
  auto by = static_cast<s::uint64_t>(step);
  return step > 0 ? (to - from) / by : (from - to) / (0 - by);
}

template <typename Number>
bool no_iterations(Number first, Number last, Number step) {
  return step > 0 ? last < first : last > first;
}

// v truncated toward zero; saturated when it does not fit, 0 for a NaN, as
// the ARM64 conversion instructions gfortran uses do.
template <typename Int, typename Real>
Int to_integer(Real v) {
  constexpr Real LIMIT = -static_cast<Real>(s::numeric_limits<Int>::min());
  if (v > -LIMIT - 1 and v < LIMIT) return static_cast<Int>(v);
  if (v == -LIMIT) return s::numeric_limits<Int>::min();
  s::feraiseexcept(FE_INVALID);
  if (s::isnan(v)) return 0;
  return v < 0 ? s::numeric_limits<Int>::min()
               : s::numeric_limits<Int>::max();
}

// An ordered comparison of a NaN signals, as the one gfortran compiles does
// (the note STOP prints); == and != do not.
template <typename Real>
bool ordered(Real a, Real b, bool result) {
  if (not result and (s::isnan(a) or s::isnan(b))) s::feraiseexcept(FE_INVALID);
  return result;
}

// X**N as libgcc's __powisf2 and __powidf2 compute it.
template <typename Real>
Real pow_int4(Real x, s::int64_t n) {
  auto left = static_cast<s::uint64_t>(n < 0 ? -n : n);
  Real result = left % 2 != 0 ? x : Real(1);
  while ((left >>= 1) != 0) {
    x = x * x;
    if (left % 2 != 0) result *= x;
  }
  return n < 0 ? 1 / result : result;
}

// X**K for an INTEGER*8 K as libgfortran's pow_r4_i8 computes it: a
// negative power inverts X first.
template <typename Real>
Real pow_int8(Real x, s::int64_t n) {
  Real result = 1;
  if (n == 0) return result;
  auto left = static_cast<s::uint64_t>(n);
  if (n < 0) {
    left = 0 - left;
    x = result / x;
  }
  while (true) {
    if (left % 2 != 0) result *= x;
    left >>= 1;
    if (left == 0) return result;
    x *= x;
  }
}

// COMPLEX values as gfortran's -fcx-fortran-rules compute with them: the
// textbook product and Smith's quotient, without C99's recovery of
// infinities. The build turns contraction into fused operations off.
template <typename Real>
struct Complex {
  Real re;
  Real im;

  friend Complex operator+(Complex a, Complex b) {
    return {a.re + b.re, a.im + b.im};
  }
  friend Complex operator-(Complex a, Complex b) {
    return {a.re - b.re, a.im - b.im};
  }
  friend Complex operator-(Complex a) { return {-a.re, -a.im}; }
  friend Complex operator*(Complex a, Complex b) {
    return {a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re};
  }
  friend Complex operator/(Complex a, Complex b) {
    if (s::fabs(b.re) < s::fabs(b.im)) {
      Real ratio = b.re / b.im;
      Real div = b.re * ratio + b.im;
      return {(a.re * ratio + a.im) / div, (a.im * ratio - a.re) / div};
    }
    Real ratio = b.im / b.re;
    Real div = b.im * ratio + b.re;
    return {(a.im * ratio + a.re) / div, (a.im - a.re * ratio) / div};
  }
  bool operator==(const Complex&) const = default;
};

// Z**N for a constant N from -1 to 2, which gfortran expands.
template <typename Real>
Complex<Real> pow_small(Complex<Real> x, s::int64_t n) {
  Complex<Real> one{1, 0};
  return n == 0 ? one : n == 1 ? x : n == 2 ? x * x : one / x;
}

// Z**N as libgfortran's pow_c4_i4 computes it: compiled for ARM64, its
// products and quotient use fused multiply-adds, unlike those above.
template <typename Real>
Complex<Real> pow_int(Complex<Real> x, s::int64_t n) {
  Complex<Real> result{1, 0};
  if (n == 0) return result;
  auto left = static_cast<s::uint64_t>(n);
  if (n < 0) {
    left = 0 - left;
    if (s::fabs(x.re) < s::fabs(x.im)) {
      Real ratio = x.re / x.im;
      Real div = s::fma(x.re, ratio, x.im);
      x = {(ratio + 0) / div, s::fma(ratio, Real(0), Real(-1)) / div};
    } else {
      Real ratio = x.im / x.re;
      Real div = s::fma(x.im, ratio, x.re);
      x = {s::fma(ratio, Real(0), Real(1)) / div, (0 - ratio) / div};
    }
  }
  while (true) {
    if (left % 2 != 0)
      result = {s::fma(result.re, x.re, -(result.im * x.im)),
                s::fma(result.re, x.im, result.im * x.re)};
    left >>= 1;
    if (left == 0) return result;
    Real cross = x.re * x.im;
    x = {s::fma(x.re, x.re, -(x.im * x.im)), cross + cross};
  }
}

// The C library's cpow, which std::pow of two s::complex does not call.
Complex<float> pow_complex(Complex<float> x, Complex<float> y);
Complex<double> pow_complex(Complex<double> x, Complex<double> y);

// Slots

inline s::int64_t slot_int(Slot v) { return static_cast<s::int64_t>(v); }
inline float slot_r4(Slot v) {
  return s::bit_cast<float>(static_cast<s::uint32_t>(v));
}
inline double slot_r8(Slot v) { return s::bit_cast<double>(v); }
inline Complex<float> slot_c8(Slot v) {
  return {slot_r4(v), slot_r4(v >> 32)};
}
inline Slot to_slot(s::int64_t v) { return static_cast<Slot>(v); }
inline Slot to_slot(bool v) { return v ? 1 : 0; }
inline Slot to_slot(float v) { return s::bit_cast<s::uint32_t>(v); }
inline Slot to_slot(double v) { return s::bit_cast<Slot>(v); }
inline Slot to_slot(Complex<float> v) {
  return to_slot(v.im) << 32 | to_slot(v.re);
}

// v wrapped around to a kind of size bytes
inline s::int64_t wrap_int(s::int64_t v, s::size_t size) {
  switch (size) {
  case 1:  return static_cast<s::int8_t>(v);
  case 2:  return static_cast<s::int16_t>(v);
  case 4:  return static_cast<s::int32_t>(v);
  default: return v;
  }
}

// the place that a slot has the address of
inline unsigned char* bytes_at(Slot address) {
  return reinterpret_cast<unsigned char*>(static_cast<s::uintptr_t>(address));
}

template <typename T>
T load_as(const unsigned char* p) {
  T v;
  s::memcpy(&v, p, sizeof v);
  return v;
}
template <typename T>
void store_as(unsigned char* p, T v) {
  s::memcpy(p, &v, sizeof v);
}
inline s::int64_t load_int(const unsigned char* p, s::size_t size) {
  switch (size) {
  case 1:  return load_as<s::int8_t>(p);
  case 2:  return load_as<s::int16_t>(p);
  case 4:  return load_as<s::int32_t>(p);
  default: return load_as<s::int64_t>(p);
  }
}
inline void store_int(unsigned char* p, s::size_t size, s::int64_t v) {
  switch (size) {
  case 1:  return store_as(p, static_cast<s::int8_t>(v));
  case 2:  return store_as(p, static_cast<s::int16_t>(v));
  case 4:  return store_as(p, static_cast<s::int32_t>(v));
  default: return store_as(p, v);
  }
}

// -1, 0 or 1 for a before, equal to or after b in the processor's
// collating sequence, the shorter one padded with blanks (F77 6.3.5).
int compare_text(s::string_view a, s::string_view b);
// without the blanks at its end
s::string_view without_blanks(s::string_view text);

} // namespace f77i

#endif // F77INTERPRET_INTERP_ARITH_H
