#include <const_math.h>

#include <cmath>

#include <utility>

#include <wide.h>

namespace f77i {

namespace {

constexpr Wide ONE{1, 0};
constexpr Wide PI{0x1.921fb54442d18p+1, 0x1.1a62633145c07p-53};
constexpr Wide LN2{0x1.62e42fefa39efp-1, 0x1.abc9e3b39803fp-56};
constexpr Wide LN10{0x1.26bb1bbb55516p+1, -0x1.f48ad494ea3e9p-53};
// degrees in a radian and radians in a degree
constexpr Wide DEGREES{0x1.ca5dc1a63c1f8p+5, -0x1.1e7ab456405f9p-49};
constexpr Wide DEGREE{0x1.1df46a2529d39p-6, 0x1.5c1d8becdd291p-62};
// pi/2 to about 210 bits, for angles up to MAX_ANGLE
constexpr double HALF_PI[] = {
  0x1.921fb54442d18p+0, 0x1.1a62633145c07p-54, -0x1.f1976b7ed8fbcp-110,
  0x1.4cf98e804177dp-164,
};
constexpr double MAX_ANGLE = 0x1p+52;

Wide wide(double v) { return {v, 0}; }

Wide scaled(Wide w, int n) {
  return {s::scalbn(w.hi, n), s::scalbn(w.lo, n)};
}

Wide absolute(Wide w) { return w.hi < 0 ? -w : w; }

Wide square_root(Wide w) {
  double root = s::sqrt(w.hi);
  if (root == 0) return {root, 0};
  Wide rest = w + -(wide(root) * wide(root));
  return two_sum(root, rest.hi / (2 * root));
}

// first + first*r2/(k*(k+1)) + ...: the series of sine and cosine with
// r2 = -r*r, of the hyperbolic ones with r*r, k the first divisor
Wide factorial_series(Wide first, Wide r2, int k) {
  Wide sum = first;
  Wide term = first;
  for (; s::fabs(term.hi) > 1e-34 * s::fabs(sum.hi); k += 2) {
    term = term * r2 / wide(static_cast<double>(k) * (k + 1));
    sum = sum + term;
  }
  return sum;
}

// sine and cosine of an angle of at most pi/4
s::pair<Wide, Wide> small_angle(Wide r) {
  Wide r2 = -(r * r);
  return {factorial_series(r, r2, 2), factorial_series(ONE, r2, 1)};
}

// of r + quadrant * pi/2
s::pair<Wide, Wide> rotated(Wide r, double quadrant) {
  auto [sine, cosine] = small_angle(r);
  switch (static_cast<int>(s::fmod(quadrant, 4) + 4) % 4) {
  case 0:  return {sine, cosine};
  case 1:  return {cosine, -sine};
  case 2:  return {-sine, -cosine};
  default: return {-cosine, sine};
  }
}

// sine and cosine of an angle of at most MAX_ANGLE
s::pair<Wide, Wide> sine_cosine(double x) {
  double quadrant = s::nearbyint(x / HALF_PI[0]);
  Wide r = wide(x);
  if (quadrant != 0)
    for (double part : HALF_PI)
      r = r + -(wide(quadrant) * wide(part));
  return rotated(r, quadrant);
}

s::pair<Wide, Wide> sine_cosine_degrees(double x) {
  double turn = s::fmod(x, 360);
  double quadrant = s::nearbyint(turn / 90);
  return rotated(wide(turn - 90 * quadrant) * DEGREE, quadrant);
}

// of half turns
s::pair<Wide, Wide> sine_cosine_pi(double x) {
  double turn = s::fmod(x, 2);
  double quadrant = s::nearbyint(turn * 2);
  return rotated(wide(turn - quadrant / 2) * PI, quadrant);
}

// The mantissa and the exponent of 2 of exp(w): small results lose bits when
// they are scaled.
s::pair<Wide, int> scaled_exponential(Wide w) {
  // far below the smallest and above the largest REAL*8
  if (s::fabs(w.hi) > 1000) return {ONE, w.hi < 0 ? -3000 : 3000};
  double n = s::nearbyint(w.hi / LN2.hi);
  Wide r = scaled(w + -(wide(n) * LN2), -4);
  Wide sum = ONE;
  Wide term = ONE;
  for (int k = 1; s::fabs(term.hi) > 1e-35; ++k) {
    term = term * r / wide(k);
    sum = sum + term;
  }
  for (int i = 0; i < 4; ++i)
    sum = sum * sum;
  return {sum, static_cast<int>(n)};
}

Wide exponential(Wide w) {
  auto [value, n] = scaled_exponential(w);
  return scaled(value, n);
}

// for |w| up to 0.1
Wide atanh_series(Wide w) {
  Wide w2 = w * w;
  Wide sum = w;
  Wide power = w;
  for (int k = 3; s::fabs(power.hi) > 1e-34 * s::fabs(sum.hi); k += 2) {
    power = power * w2;
    sum = sum + power / wide(k);
  }
  return sum;
}

Wide logarithm(Wide w);

// log(1 + w)
Wide logarithm_1p(Wide w) {
  if (s::fabs(w.hi) < 0.1)
    return scaled(atanh_series(w / (wide(2) + w)), 1);
  return logarithm(ONE + w);
}

Wide logarithm(Wide w) {
  if (s::fabs(w.hi - 1) < 0.1) return logarithm_1p(w + wide(-1));
  double near = s::log(w.hi);
  if (not s::isfinite(near)) return wide(near);
  return wide(near) + (w * exponential(wide(-near)) + wide(-1));
}

Wide hyperbolic_sine(Wide w) {
  if (s::fabs(w.hi) < 0.5) return factorial_series(w, w * w, 2);
  Wide size = absolute(w);
  Wide value = exponential(size + -LN2) + -exponential(-size + -LN2);
  return w.hi < 0 ? -value : value;
}

Wide hyperbolic_cosine(Wide w) {
  Wide size = absolute(w);
  return exponential(size + -LN2) + exponential(-size + -LN2);
}

Wide hyperbolic_tangent(Wide w) {
  // 1 in 100 bits, where the cosine may not be finite
  if (s::fabs(w.hi) > 40) return wide(s::copysign(1, w.hi));
  return hyperbolic_sine(w) / hyperbolic_cosine(w);
}

Wide inverse_hyperbolic_tangent(Wide w) {
  if (s::fabs(w.hi) < 0.1) return atanh_series(w);
  return scaled(logarithm((ONE + w) / (ONE + -w)), -1);
}

Wide inverse_hyperbolic_sine(double x) {
  double size = s::fabs(x);
  Wide value = size > 1e18
      ? logarithm(wide(size)) + LN2
      : size > 0.1
          ? logarithm(wide(size) +
                      square_root(wide(size) * wide(size) + ONE))
          : atanh_series(wide(size) /
                         square_root(wide(size) * wide(size) + ONE));
  return x < 0 ? -value : value;
}

Wide inverse_hyperbolic_cosine(double x) {
  if (x > 1e18) return logarithm(wide(x)) + LN2;
  Wide above = two_sum(x, -1);
  return logarithm_1p(above + square_root(above * two_sum(x, 1)));
}

Wide arc_tangent(Wide w) {
  double near = s::atan(w.hi);
  if (s::isnan(near)) return wide(near);
  auto [sine, cosine] = sine_cosine(near);
  Wide tangent = sine / cosine;
  return wide(near) + (w + -tangent) / (ONE + w * tangent);
}

// the angle of the point (x, y)
Wide angle(Wide y, Wide x) {
  if (y.hi == 0)
    return s::signbit(x.hi) ? (s::signbit(y.hi) ? -PI : PI) : y;
  Wide half = scaled(PI, -1);
  if (s::fabs(y.hi) > s::fabs(x.hi)) {
    Wide rest = arc_tangent(x / y);
    return (y.hi < 0 ? -half : half) + -rest;
  }
  Wide value = arc_tangent(y / x);
  if (x.hi > 0) return value;
  return value + (y.hi < 0 ? -PI : PI);
}

// the other side of a right triangle with hypotenuse 1
Wide complement(double x) {
  return square_root(two_sum(1, -x) * two_sum(1, x));
}

Wide hypotenuse(double a, double b) {
  double large = s::fmax(s::fabs(a), s::fabs(b));
  if (large == 0) return {0, 0};
  int n = s::ilogb(large);
  Wide x = wide(s::scalbn(a, -n));
  Wide y = wide(s::scalbn(b, -n));
  return scaled(square_root(x * x + y * y), n);
}

s::optional<Wide> real_function(IF f, double x, double y) {
  bool angles = s::fabs(x) <= MAX_ANGLE;
  switch (f) {
  case IF::SQRT:   return square_root(wide(x));
  case IF::LOG:    return logarithm(wide(x));
  case IF::LOG10:  return logarithm(wide(x)) / LN10;
  case IF::ASIN:   return angle(wide(x), complement(x));
  case IF::ACOS:   return angle(complement(x), wide(x));
  case IF::ATAN:   return arc_tangent(wide(x));
  case IF::ATAN2:  return angle(wide(x), wide(y));
  case IF::SINH:   return hyperbolic_sine(wide(x));
  case IF::COSH:   return hyperbolic_cosine(wide(x));
  case IF::TANH:   return hyperbolic_tangent(wide(x));
  case IF::ASINH:  return inverse_hyperbolic_sine(x);
  case IF::ACOSH:  return inverse_hyperbolic_cosine(x);
  case IF::ATANH:  return inverse_hyperbolic_tangent(wide(x));
  case IF::HYPOT:  return hypotenuse(x, y);
  case IF::ASIND:  return angle(wide(x), complement(x)) * DEGREES;
  case IF::ACOSD:  return angle(complement(x), wide(x)) * DEGREES;
  case IF::ATAND:  return arc_tangent(wide(x)) * DEGREES;
  case IF::ATAN2D: return angle(wide(x), wide(y)) * DEGREES;
  case IF::ASINPI: return angle(wide(x), complement(x)) / PI;
  case IF::ACOSPI: return angle(complement(x), wide(x)) / PI;
  case IF::ATANPI: return arc_tangent(wide(x)) / PI;
  case IF::ATAN2PI: return angle(wide(x), wide(y)) / PI;

  // zeros and infinities are the native's
  case IF::SINPI: case IF::COSPI: case IF::TANPI: {
    auto [sine, cosine] = sine_cosine_pi(x);
    if (sine.hi == 0 or cosine.hi == 0) return s::nullopt;
    return f == IF::SINPI ? sine : f == IF::COSPI ? cosine : sine / cosine;
  }

  case IF::SIND: {
    Wide sine = sine_cosine_degrees(x).first;
    return sine.hi == 0 ? wide(s::copysign(0, x)) : sine;
  }

  // without the sign of a zero
  case IF::COSD:   return sine_cosine_degrees(x).second + Wide{0, 0};

  case IF::TAND: {
    auto [sine, cosine] = sine_cosine_degrees(x);
    if (cosine.hi == 0) return s::nullopt;
    // -0 at odd multiples of 180 degrees above 0
    if (sine.hi == 0)
      return wide(s::copysign(0, s::fmod(x, 360) == 0 ? x : -x));
    return sine / cosine;
  }

  case IF::SIN: case IF::COS: case IF::TAN: case IF::COTAN: {
    if (f == IF::COTAN and x == 0) return s::nullopt;
    // the native's x + pi/2 is x
    if (f == IF::COTAN and not angles) return wide(s::cos(x) / s::sin(x));
    if (not angles) return s::nullopt;
    auto [sine, cosine] = sine_cosine(x);
    if (f == IF::SIN) return sine;
    if (f == IF::COS) return cosine;
    return f == IF::TAN ? sine / cosine : cosine / sine;
  }

  default:
    return s::nullopt;
  }
}

WideComplex complex_root(double x, double y) {
  if (x == 0 and y == 0) return {{0, 0}, {y, 0}};
  // even, so that the root of the scale is exact; the sum stays finite
  int n = s::ilogb(s::fmax(s::fabs(x), s::fabs(y))) / 2 * 2;
  Wide size = hypotenuse(s::scalbn(x, -n), s::scalbn(y, -n));
  Wide large = square_root(
      scaled(size + wide(s::fabs(s::scalbn(x, -n))), -1));
  Wide small = scaled(wide(s::fabs(y)) / scaled(large, 1), -n / 2);
  large = scaled(large, n / 2);
  Wide im = x < 0 ? large : small;
  return {x < 0 ? small : large, s::signbit(y) ? -im : im};
}

s::optional<WideComplex> complex_function(IF f, double x, double y) {
  switch (f) {
  case IF::SQRT:
    return complex_root(x, y);

  case IF::LOG: {
    // near the unit circle from |z|**2 - 1, which cancels
    double large = s::fmax(s::fabs(x), s::fabs(y));
    double small = s::fmin(s::fabs(x), s::fabs(y));
    Wide size = large > 0.5 and large < 2
        ? scaled(logarithm_1p(two_sum(large, -1) * two_sum(large, 1) +
                              wide(small) * wide(small)), -1)
        : logarithm(hypotenuse(x, y));
    return WideComplex{size, angle(wide(y), wide(x))};
  }

  case IF::SIN: case IF::COS: case IF::TAN: {
    if (s::fabs(x) > MAX_ANGLE) return s::nullopt;
    auto [sine, cosine] = sine_cosine(x);
    Wide sinh = hyperbolic_sine(wide(y));
    Wide cosh = hyperbolic_cosine(wide(y));
    if (f == IF::SIN) return WideComplex{sine * cosh, cosine * sinh};
    if (f == IF::COS) return WideComplex{cosine * cosh, -(sine * sinh)};
    Wide norm = cosine * cosine + sinh * sinh;
    return WideComplex{sine * cosine / norm, sinh * cosh / norm};
  }

  case IF::SINH: case IF::COSH: case IF::TANH: {
    if (s::fabs(y) > MAX_ANGLE) return s::nullopt;
    auto [sine, cosine] = sine_cosine(y);
    Wide sinh = hyperbolic_sine(wide(x));
    Wide cosh = hyperbolic_cosine(wide(x));
    if (f == IF::SINH) return WideComplex{sinh * cosine, cosh * sine};
    if (f == IF::COSH) return WideComplex{cosh * cosine, sinh * sine};
    Wide norm = cosine * cosine + sinh * sinh;
    return WideComplex{sinh * cosh / norm, sine * cosine / norm};
  }

  default:
    return s::nullopt;
  }
}

// f(-0) is -0
bool is_odd(IF f) {
  switch (f) {
  case IF::SIN: case IF::TAN: case IF::ASIN: case IF::ATAN: case IF::SINH:
  case IF::TANH: case IF::ASINH: case IF::ATANH: case IF::SIND:
  case IF::TAND: case IF::ASIND: case IF::ATAND: case IF::SQRT:
    return true;

  default:
    return false;
  }
}

// EXP(x), or for a COMPLEX type EXP((x,y))
s::optional<Constant> fold_exponential(FunType type, double x, double y) {
  if (s::fabs(y) > MAX_ANGLE) return s::nullopt;
  bool complex = type.type == TY::COMPLEX;
  s::size_t size = complex ? type.size / 2 : type.size;
  auto [value, n] = scaled_exponential(wide(x));
  Constant out;
  if (complex) {
    auto [sine, cosine] = sine_cosine(y);
    out.re = rounded(value * cosine, size, n);
    out.im = rounded(value * sine, size, n);
  } else {
    out.re = rounded(value, size, n);
  }
  if (not s::isfinite(out.re) or not s::isfinite(out.im)) return s::nullopt;
  return out;
}

// not wrapped around
s::optional<Constant> fold_integer(IF f, s::span<const Constant> x) {
  Constant out;
  if (f == IF::DIM) {
    if (x[0].integer > x[1].integer)
      out.integer = x[0].integer - x[1].integer;
    return out;
  }
  if (f != IF::SIGN) return s::nullopt;
  out.integer = (x[0].integer < 0) != (x[1].integer < 0) ? -x[0].integer
                                                         : x[0].integer;
  return out;
}

bool is_finite(Wide w) { return s::isfinite(w.hi) and s::isfinite(w.lo); }

} // namespace

s::optional<Constant> fold_intrinsic(
    IF f,
    FunType type,
    s::span<const Constant> x)
{
  if (x.empty()) return s::nullopt;
  if (type.type == TY::INTEGER) return fold_integer(f, x);
  for (const Constant& v : x)
    if (not s::isfinite(v.re) or not s::isfinite(v.im)) return s::nullopt;
  if (f == IF::EXP) return fold_exponential(type, x[0].re, x[0].im);
  Constant out;
  // not wrapped around to the kind of the result
  if (f == IF::FLOOR or f == IF::CEILING or f == IF::NINT) {
    if (s::fabs(x[0].re) >= 0x1P62) return s::nullopt;
    out.integer = static_cast<Int128>(
        f == IF::FLOOR ? s::floor(x[0].re)
                       : f == IF::NINT ? s::round(x[0].re)
                                       : s::ceil(x[0].re));
    return out;
  }
  if (type.type != TY::COMPLEX) {
    if (x[0].re == 0 and is_odd(f)) return x[0];
    if (f == IF::COTAND) {
      Constant turned;
      turned.re = rounded(two_sum(x[0].re, 90), type.size);
      auto tangent = fold_intrinsic(IF::TAND, type, {&turned, 1});
      if (tangent) tangent->re = -tangent->re;
      return tangent;
    }
    s::optional<Wide> w =
        real_function(f, x[0].re, x.size() > 1 ? x[1].re : 0);
    if (not w or not is_finite(*w)) return s::nullopt;
    out.re = rounded(*w, type.size);
    return out;
  }
  if (f == IF::ABS) {
    Wide size = hypotenuse(x[0].re, x[0].im);
    if (not is_finite(size)) return s::nullopt;
    out.re = rounded(size, type.size / 2);
    return out;
  }
  // two references for gfortran, whose values are rounded
  if (f == IF::COTAN) {
    auto cosine = fold_intrinsic(IF::COS, type, x);
    auto sine = fold_intrinsic(IF::SIN, type, x);
    if (not cosine or not sine) return s::nullopt;
    return fold_arithmetic(BOP::DIV, type, *cosine, *sine, false);
  }
  s::optional<WideComplex> z = complex_function(f, x[0].re, x[0].im);
  if (not z or not is_finite(z->re) or not is_finite(z->im))
    return s::nullopt;
  out.re = rounded(z->re, type.size / 2);
  out.im = rounded(z->im, type.size / 2);
  return out;
}

} // namespace f77i
