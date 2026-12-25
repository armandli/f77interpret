#include <special_functions.h>

#include <cmath>
#include <cstddef>

#include <limits>
#include <numbers>

namespace f77i {

namespace {

// ------------------------------------------------------------------
// ERFC_SCALED: W. J. Cody's rational approximations (CALERF), those of
// libgfortran
// ------------------------------------------------------------------

constexpr double A[] = {
  3.16112374387056560E00, 1.13864154151050156E02, 3.77485237685302021E02,
  3.20937758913846947E03, 1.85777706184603153E-1,
};
constexpr double B[] = {
  2.36012909523441209E01, 2.44024637934444173E02, 1.28261652607737228E03,
  2.84423683343917062E03,
};
constexpr double C[] = {
  5.64188496988670089E-1, 8.88314979438837594E0, 6.61191906371416295E01,
  2.98635138197400131E02, 8.81952221241769090E02, 1.71204761263407058E03,
  2.05107837782607147E03, 1.23033935479799725E03, 2.15311535474403846E-8,
};
constexpr double D[] = {
  1.57449261107098347E01, 1.17693950891312499E02, 5.37181101862009858E02,
  1.62138957456669019E03, 3.29079923573345963E03, 4.36261909014324716E03,
  3.43936767414372164E03, 1.23033935480374942E03,
};
constexpr double P[] = {
  3.05326634961232344E-1, 3.60344899949804439E-1, 1.25781726111229246E-1,
  1.60837851487422766E-2, 6.58749161529837803E-4, 1.63153871373020978E-2,
};
constexpr double Q[] = {
  2.56852019228982242E00, 1.87295284992346047E00, 5.27905102951428412E-1,
  6.05183413124413191E-2, 2.33520497626869185E-3,
};
constexpr double INVERSE_ROOT_PI = 5.6418958354775628695E-1;

// exp(sign * y**2), with y**2 in two parts: one of few bits, and the rest
template <typename Real>
Real exp_square(Real y, Real sign) {
  Real part = s::trunc(y * 16) / 16;
  Real rest = (y - part) * (y + part);
  return s::exp(sign * part * part) * s::exp(sign * rest);
}

// a * b + c as GCC compiles it for libgfortran: with one rounding in the
// loops that it unrolls, the short ones, and with two in the others.
template <bool UNROLLED, typename Real>
Real product_sum(Real a, Real b, double c) {
  if constexpr (UNROLLED) return s::fma(a, b, Real(c));
  Real product = a * b;
  return product + Real(c);
}

// The last coefficient is that of the highest power.
template <bool UNROLLED, typename Real, s::size_t COUNT>
Real numerator(const double (&factors)[COUNT], Real x) {
  auto sum = Real(factors[COUNT - 1]);
  for (s::size_t i = 0; i < COUNT - 1; ++i)
    sum = product_sum<UNROLLED>(sum, x, factors[i]);
  return sum;
}

// The factor of the highest power is 1.
template <bool UNROLLED, typename Real, s::size_t COUNT>
Real denominator(const double (&factors)[COUNT], Real x) {
  Real sum = 1;
  for (double factor : factors)
    sum = product_sum<UNROLLED>(sum, x, factor);
  return sum;
}

template <typename Real>
Real scaled(Real x) {
  if (s::isnan(x)) return x;
  constexpr bool SINGLE = sizeof(Real) == sizeof(float);
  // below TINY the square does not matter; beyond LARGE the value is
  // 1 / (x * sqrt(pi)) and then 0; before LOWEST it overflows
  constexpr Real TINY = SINGLE ? Real(5.96e-8) : Real(1.11e-16);
  constexpr Real LARGE = SINGLE ? Real(2.9e3) : Real(6.71e7);
  constexpr Real HUGE_ONE = SINGLE ? Real(4.79e37) : Real(2.53e307);
  constexpr Real LOWEST = SINGLE ? Real(-9.382) : Real(-26.628);
  Real y = s::fabs(x);
  if (y <= Real(0.46875)) {
    Real square = y > TINY ? y * y : 0;
    Real erf = x * numerator<true>(A, square) /
               denominator<true>(B, square);
    return s::exp(square) * (1 - erf);
  }
  Real result = 0;
  if (y <= 4) {
    result = numerator<false>(C, y) / denominator<false>(D, y);
  } else if (y < LARGE) {
    Real square = 1 / (y * y);
    result = square * numerator<true>(P, square) /
             denominator<true>(Q, square);
    result = (Real(INVERSE_ROOT_PI) - result) / y;
  } else if (y < HUGE_ONE) {
    result = Real(INVERSE_ROOT_PI) / y;
  }
  if (x >= 0) return result;
  if (x < LOWEST) return s::numeric_limits<Real>::infinity();
  return 2 * exp_square(y, Real(1)) - result;
}

// ------------------------------------------------------------------
// half turns
// ------------------------------------------------------------------

// pi is their sum
constexpr double PI = s::numbers::pi;
constexpr double PI_REST = 0x1.1a62633145c07p-53;

// The functions of a half turns, from 0 to 0.25: those of the nearest
// REAL*8 value, and what the rest of the angle adds.
double small_sine(double a) {
  double angle = a * PI;
  double rest = s::fma(a, PI, -angle) + a * PI_REST;
  return s::sin(angle) + rest * s::cos(angle);
}
double small_cosine(double a) {
  double angle = a * PI;
  double rest = s::fma(a, PI, -angle) + a * PI_REST;
  return s::cos(angle) - rest * s::sin(angle);
}
double small_tangent(double a) {
  double angle = a * PI;
  double rest = s::fma(a, PI, -angle) + a * PI_REST;
  double value = s::tan(angle);
  return value + rest * (1 + value * value);
}

} // namespace

float scaled_erfc(float x) { return scaled(x); }
double scaled_erfc(double x) { return scaled(x); }

double sine_pi(double x) {
  double turn = s::remainder(x, 2.0);
  double a = s::fabs(turn);
  if (a == 0 or a == 1) return s::copysign(0.0, x);
  if (a > 0.5) a = 1 - a;
  return s::copysign(a <= 0.25 ? small_sine(a) : small_cosine(0.5 - a), turn);
}

double cosine_pi(double x) {
  double a = s::fabs(s::remainder(x, 2.0));
  if (a == 0.5) return 0;
  bool negative = a > 0.5;
  if (negative) a = 1 - a;
  double value = a <= 0.25 ? small_cosine(a) : small_sine(0.5 - a);
  return negative ? -value : value;
}

// The signs of zeros and infinities are those of sine_pi / cosine_pi.
double tangent_pi(double x) {
  if (not s::isfinite(x)) return s::numeric_limits<double>::quiet_NaN();
  double turn = s::remainder(x, 2.0);
  bool odd = s::fabs(turn) > 0.5;
  double part = odd ? turn - s::copysign(1.0, turn) : turn;
  double a = s::fabs(part);
  if (a == 0) return odd ? -s::copysign(0.0, x) : s::copysign(0.0, x);
  double value = a == 0.25 ? 1 : a < 0.25 ? small_tangent(a)
               : a == 0.5 ? s::numeric_limits<double>::infinity()
                          : 1 / small_tangent(0.5 - a);
  return s::copysign(value, part);
}

double half_turns(double angle) {
  double turns = angle / PI;
  double rest = s::fma(-turns, PI, angle) - turns * PI_REST;
  return turns + rest / PI;
}

bool is_out_of_range(double x, s::int64_t size, bool rounded) {
  if (size == -s::int64_t{sizeof(double)}) return false;
  if (size < 0)
    return s::isfinite(x) and s::fabs(x) > s::numeric_limits<float>::max();
  double value = rounded ? s::round(x) : s::trunc(x);
  double limit = s::ldexp(1.0, static_cast<int>(8 * size - 1));
  // a NaN is in no range
  return not (value >= -limit and value < limit);
}

bool is_out_of_range(s::int64_t x, s::int64_t size, bool) {
  if (size < 0 or size >= 8) return false;
  s::int64_t limit = s::int64_t{1} << (8 * size - 1);
  return x < -limit or x >= limit;
}

} // namespace f77i
