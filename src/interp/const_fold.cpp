#include <const_fold.h>

#include <cassert>
#include <cctype>
#include <cmath>
#include <cstdlib>

#include <bit>
#include <limits>
#include <string>

#include <arith.h>
#include <wide.h>

namespace f77i {

namespace {

template <typename T>
void append_as(s::string& out, T value) {
  char bytes[sizeof(T)];
  s::memcpy(bytes, &value, sizeof(T));
  out.append(bytes, sizeof(T));
}

// a*b + sign*c*d as the double nearest to the exact value and a rest that
// has the sign of what is left of it: enough for rounded() to be exact too.
Wide sum_of_products(double a, double b, double sign, double c, double d) {
  double first = a * b;
  double second = sign * (c * d);
  // the terms as a sum of doubles whose bits do not overlap, the smallest
  // first (Shewchuk)
  double parts[4];
  s::size_t count = 0;
  for (double term : {first, s::fma(a, b, -first), second,
                      s::fma(sign * c, d, -second)}) {
    s::size_t kept = 0;
    for (s::size_t i = 0; i < count; ++i) {
      Wide sum = two_sum(term, parts[i]);
      if (sum.lo != 0) parts[kept++] = sum.lo;
      term = sum.hi;
    }
    if (term != 0) parts[kept++] = term;
    count = kept;
  }
  if (count == 0) return {first + second, 0};
  Wide sum{parts[--count], 0};
  while (count > 0 and sum.lo == 0)
    sum = two_sum(sum.hi, parts[--count]);
  // a tie that a smaller part breaks away from the even neighbour
  if (count > 0 and (sum.lo < 0) == (parts[count - 1] < 0)) {
    double next = sum.hi + 2 * sum.lo;
    if (next - sum.hi == 2 * sum.lo) sum = {next, -sum.lo};
  }
  return sum;
}

template <typename T>
T power(T one, T base, s::int64_t n) {
  auto left = static_cast<s::uint64_t>(n);
  if (n < 0) {
    left = 0 - left;
    base = one / base;
  }
  T result = one;
  while (left != 0) {
    if (left % 2 != 0) result = result * base;
    left >>= 1;
    if (left != 0) base = base * base;
  }
  return result;
}

template <typename Real>
double real_operation(BOP op, Real a, Real b) {
  switch (op) {
  case BOP::ADD: return a + b;
  case BOP::SUB: return a - b;
  case BOP::MUL: return a * b;
  case BOP::DIV: return a / b;
  default:
    return static_cast<Real>(s::pow(static_cast<double>(a),
                                    static_cast<double>(b)));
  }
}

s::optional<Int128> int_power(Int128 base, Int128 n) {
  if (base == 0 and n < 0) return s::nullopt;
  if (n < 0 or base == 0 or base == 1 or base == -1) {
    if (n == 0) return 1;
    if (base == -1) return n % 2 == 0 ? 1 : -1;
    return base == 1 ? 1 : 0;
  }
  Int128 result = 1;
  for (; n > 0; --n)
    if (__builtin_mul_overflow(result, base, &result)) return s::nullopt;
  return result;
}

s::optional<Constant> fold_integer(
    BOP op,
    s::size_t size,
    Int128 a,
    Int128 b)
{
  Constant out;
  bool overflow = false;
  switch (op) {
  case BOP::ADD:
    overflow = __builtin_add_overflow(a, b, &out.integer);

  break; case BOP::SUB:
    overflow = __builtin_sub_overflow(a, b, &out.integer);

  break; case BOP::MUL:
    overflow = __builtin_mul_overflow(a, b, &out.integer);

  break; case BOP::DIV:
    if (b == 0) return s::nullopt;
    if (b == -1) overflow = __builtin_sub_overflow(0, a, &out.integer);
    else out.integer = a / b;

  break; case BOP::POW:
    // gfortran's value for a power it does not work out
    if (a > 1 and b >= static_cast<Int128>(8 * size))
      out.integer = Int128{1} << (8 * size - 1);
    else if (auto power = int_power(a, b)) out.integer = *power;
    else return s::nullopt;

  break; default:
    assert(false); // should never get here
  }
  if (overflow) return s::nullopt;
  return out;
}

s::optional<Constant> fold_real(
    BOP op,
    s::size_t size,
    const Constant& a,
    const Constant& b,
    bool int_power)
{
  Constant out;
  if (int_power) {
    if (b.integer != static_cast<s::int64_t>(b.integer)) return s::nullopt;
    Wide w = power(Wide{1, 0}, Wide{a.re, 0},
                   static_cast<s::int64_t>(b.integer));
    if (not s::isfinite(w.hi) or not s::isfinite(w.lo)) return s::nullopt;
    out.re = rounded(w, size);
  } else if (op == BOP::DIV and b.re == 0) {
    return s::nullopt;
  } else if (size == 4) {
    out.re = real_operation(op, static_cast<float>(a.re),
                            static_cast<float>(b.re));
  } else {
    out.re = real_operation(op, a.re, b.re);
  }
  // too small, without its sign
  if (out.re == 0 and a.re != 0 and op != BOP::ADD and op != BOP::SUB and
      (int_power or b.re != 0))
    out.re = 0;
  return out;
}

s::optional<Constant> fold_complex(
    BOP op,
    s::size_t part,
    const Constant& a,
    const Constant& b,
    bool int_power)
{
  WideComplex x{{a.re, 0}, {a.im, 0}};
  WideComplex y{{b.re, 0}, {b.im, 0}};
  WideComplex z{};
  int exponent = 0;         // of 2, z's scale
  switch (op) {
  case BOP::ADD:
    z = {x.re + y.re, x.im + y.im};

  break; case BOP::SUB:
    z = {x.re + -y.re, x.im + -y.im};

  break; case BOP::MUL:
    z = {sum_of_products(a.re, b.re, -1, a.im, b.im),
         sum_of_products(a.re, b.im, 1, a.im, b.re)};

  break; case BOP::DIV: {
    // the squares of the parts of y stay in range
    double large = s::fmax(s::fabs(b.re), s::fabs(b.im));
    if (large == 0 or not s::isfinite(large)) return s::nullopt;
    if (int n = s::ilogb(large); n > 500 or n < -500) {
      exponent = -n;
      y = {{s::scalbn(b.re, -n), 0}, {s::scalbn(b.im, -n), 0}};
    }
    z = x / y;
  }

  break; default:
    if (not int_power) {
      Complex<double> w = pow_complex(Complex<double>{a.re, a.im},
                                      Complex<double>{b.re, b.im});
      z = {{w.re, 0}, {w.im, 0}};
    } else if (b.integer == static_cast<s::int64_t>(b.integer)) {
      z = power(WideComplex{{1, 0}, {0, 0}}, x,
                static_cast<s::int64_t>(b.integer));
    } else {
      return s::nullopt;
    }
  }
  for (double v : {z.re.hi, z.re.lo, z.im.hi, z.im.lo})
    if (not s::isfinite(v)) return s::nullopt;
  Constant out;
  out.re = rounded(z.re, part, exponent);
  out.im = rounded(z.im, part, exponent);
  if (op == BOP::MUL or op == BOP::DIV) {
    // gfortran: a real part that is too small is 0 without its sign, and
    // then an imaginary one too; alone the imaginary one keeps its sign
    if (out.im == 0) out.im = s::copysign(0, z.im.hi);
    if (out.re == 0 and ((a.re != 0 and b.re != 0) or
                         (a.im != 0 and b.im != 0))) {
      out.re = 0;
      if (out.im == 0) out.im = 0;
    }
  }
  return out;
}

template <typename T>
bool compare(BOP op, T a, T b) {
  switch (op) {
  case BOP::EQ: return a == b;
  case BOP::NE: return a != b;
  case BOP::LT: return a < b;
  case BOP::LE: return a <= b;
  case BOP::GT: return a > b;
  default:      return a >= b;
  }
}

} // namespace

double real_constant(s::string_view text, s::size_t size) {
  s::string digits;
  s::string exponent;
  bool in_exponent = false;
  for (char c : text) {
    if (c == '_') break;
    if (c == ' ' or c == '\t') continue;
    if (c == 'd' or c == 'D' or c == 'e' or c == 'E') in_exponent = true;
    else (in_exponent ? exponent : digits) += c;
  }
  s::string number = digits + "E" + (exponent.empty() ? "0" : exponent);
  double v = size == 4 ? s::strtof(number.c_str(), nullptr)
                       : s::strtod(number.c_str(), nullptr);
  // rounded up to the smallest denormal: compare the text with it, for
  // REAL*8 both scaled by 1D200, where it has all its digits
  if (size == 4 and s::fabs(v) == s::numeric_limits<float>::denorm_min() and
      s::fabs(s::strtod(number.c_str(), nullptr)) < s::fabs(v))
    return 0;
  if (size == 8 and
      s::fabs(v) == s::numeric_limits<double>::denorm_min()) {
    s::string scaled =
        digits + "E" + s::to_string(s::atol(exponent.c_str()) + 200);
    if (s::fabs(s::strtod(scaled.c_str(), nullptr)) <
        4.9406564584124654417656879286822E-124)
      return 0;
  }
  return v;
}

s::optional<Int128> integer_constant(s::string_view text) {
  Int128 value = 0;
  for (char c : text) {
    if (c == '_') break;
    if (not s::isdigit(static_cast<unsigned char>(c))) continue;
    if (value >> 122 != 0) return s::nullopt;
    value = value * 10 + (c - '0');
  }
  return value;
}

Constant convert_constant(const Constant& value, FunType from, FunType to) {
  Constant out = value;
  bool from_int = from.type == TY::INTEGER or from.type == TY::LOGICAL;
  switch (to.type) {
  case TY::INTEGER:
    if (not from_int) out.integer = to_integer<s::int64_t>(value.re);

  break; case TY::LOGICAL:
    out.integer = value.integer != 0 ? 1 : 0;

  break; case TY::REAL: case TY::DOUBLE: case TY::COMPLEX: {
    bool single = to.type == TY::REAL or
                  (to.type == TY::COMPLEX and to.size == 8);
    if (from_int)
      out.re = single ? static_cast<double>(static_cast<float>(value.integer))
                      : static_cast<double>(value.integer);
    else if (single)
      out.re = to_single(value.re);
    if (from.type != TY::COMPLEX) out.im = 0;
    else if (single) out.im = to_single(value.im);
  }

  break; default:
    assert(false); // should never get here
  }
  return out;
}

s::optional<Constant> fold_arithmetic(
    BOP op,
    FunType type,
    const Constant& left,
    const Constant& right,
    bool int_power)
{
  if (type.type == TY::INTEGER)
    return fold_integer(op, type.size, left.integer, right.integer);
  if (type.type == TY::COMPLEX)
    return fold_complex(op, type.size / 2, left, right, int_power);
  return fold_real(op, type.size, left, right, int_power);
}

bool fold_comparison(
    BOP op,
    FunType type,
    const Constant& left,
    const Constant& right)
{
  if (type.type == TY::INTEGER)
    return compare(op, left.integer, right.integer);
  if (type.type == TY::COMPLEX)
    return (left.re == right.re and left.im == right.im) == (op == BOP::EQ);
  return compare(op, left.re, right.re);
}

Constant negated(const Constant& value, FunType type) {
  Constant out = value;
  // unsigned: the smallest Int128 has no negative
  if (type.type == TY::INTEGER)
    out.integer = static_cast<Int128>(
        0 - static_cast<unsigned __int128>(out.integer));
  out.re = -out.re;
  out.im = -out.im;
  return out;
}

void append_value(s::string& out, const Constant& value, FunType type) {
  switch (type.type) {
  case TY::REAL:
    append_as(out, static_cast<float>(value.re));

  break; case TY::DOUBLE:
    append_as(out, value.re);

  break; case TY::COMPLEX:
    if (type.size == 8)
      append_as(out, Complex<float>{static_cast<float>(value.re),
                                      static_cast<float>(value.im)});
    else
      append_as(out, Complex<double>{value.re, value.im});

  break; default: {
    auto integer = static_cast<s::int64_t>(value.integer);
    if (type.size == 1) append_as(out, static_cast<s::int8_t>(integer));
    else if (type.size == 2)
      append_as(out, static_cast<s::int16_t>(integer));
    else if (type.size == 4)
      append_as(out, static_cast<s::int32_t>(integer));
    else append_as(out, integer);
  }
  }
}

Constant stored_value(const char* at, FunType type) {
  auto* from = reinterpret_cast<const unsigned char*>(at);
  Constant value;
  switch (type.type) {
  case TY::REAL:
    value.re = load_as<float>(from);

  break; case TY::DOUBLE:
    value.re = load_as<double>(from);

  break; case TY::COMPLEX:
    if (type.size == 8) {
      auto z = load_as<Complex<float>>(from);
      value.re = z.re;
      value.im = z.im;
    } else {
      auto z = load_as<Complex<double>>(from);
      value.re = z.re;
      value.im = z.im;
    }

  break; default:
    value.integer = load_int(from, type.size);
  }
  return value;
}

} // namespace f77i
