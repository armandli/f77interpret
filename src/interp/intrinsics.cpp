#include <intrinsics.h>

#include <sys/resource.h>
#include <unistd.h>

#include <cfenv>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <ctime>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <functional>
#include <limits>
#include <type_traits>

#include <arith.h>
#include <calendar.h>
#include <random_state.h>
#include <special_functions.h>
#include <system_calls.h>
#include <typing.h>

// The functions are gfortran's (GCC 16) as it compiles them for ARM64
// without optimization: the same C library functions, and the same formulas
// for what it expands in place, also for shifts and other arguments that the
// standard does not allow (ADR-050).

namespace f77i {

namespace {

// ------------------------------------------------------------------
// numeric functions
// ------------------------------------------------------------------

template <typename Real>
Real positive_difference(Real a, Real b) {
  Real d = a - b;
  return ordered(d, Real(0), d <= 0) ? 0 : d;
}

template <typename Real>
Real modulo(Real a, Real b) {
  Real rest = s::fmod(a, b);
  if (rest == 0) return s::copysign(Real(0), b);
  bool differ = ordered(a, Real(0), a < 0) != ordered(b, Real(0), b < 0);
  return differ ? rest + b : rest;
}

// x truncated, to a kind of less than 4 bytes by way of INTEGER*4
template <typename Int, typename Real>
Int cut(Real x) {
  using Wide = s::conditional_t<sizeof(Int) == 8, s::int64_t, s::int32_t>;
  return static_cast<Int>(to_integer<Wide>(x));
}

template <typename Int, typename Real>
Int rounded_down(Real x) {
  Int n = cut<Int>(x);
  auto back = static_cast<Real>(n);
  return ordered(back, x, back <= x) ? n : static_cast<Int>(wrap_sub(n, 1));
}

template <typename Int, typename Real>
Int rounded_up(Real x) {
  Int n = cut<Int>(x);
  auto back = static_cast<Real>(n);
  return ordered(back, x, back >= x) ? n : static_cast<Int>(wrap_add(n, 1));
}

template <typename Real>
constexpr int DIGITS = s::numeric_limits<Real>::digits;
template <typename Real>
constexpr Real NOT_A_NUMBER = s::numeric_limits<Real>::quiet_NaN();

template <typename Real>
Real spacing(Real x) {
  if (not s::isfinite(x)) return NOT_A_NUMBER<Real>;
  if (x == 0) return s::numeric_limits<Real>::min();
  int exponent = 0;
  s::frexp(x, &exponent);
  return s::scalbn(Real(1),
                   s::max(exponent - DIGITS<Real>,
                          s::numeric_limits<Real>::min_exponent - 1));
}

template <typename Real>
Real relative_spacing(Real x) {
  if (not s::isfinite(x)) return NOT_A_NUMBER<Real>;
  int exponent = 0;
  s::frexp(x, &exponent);
  return s::scalbn(s::fabs(x), x == 0 ? 0 : DIGITS<Real> - exponent);
}

template <typename Real>
Real fraction(Real x) {
  int exponent = 0;
  return s::isfinite(x) ? s::frexp(x, &exponent) : NOT_A_NUMBER<Real>;
}

template <typename Real>
s::int64_t exponent_of(Real x) {
  if (not s::isfinite(x)) return INT32_MAX;
  int exponent = 0;
  s::frexp(x, &exponent);
  return exponent;
}

// an infinity of the sign of v
template <typename Real>
Real toward_sign(double v) {
  constexpr Real INFINITE = s::numeric_limits<Real>::infinity();
  return s::signbit(v) ? -INFINITE : INFINITE;
}

// ------------------------------------------------------------------
// angles in degrees, as libgfortran's sind, cosd and tand
// ------------------------------------------------------------------

// x degrees in radians, from a constant in two parts
float radians(float x) {
  return s::fma(x, 0x1.1ep-6F, x * -0x1.72bb5ap-19F);
}
double radians(double x) {
  return s::fma(x, 0x1.1df46p-6, x * s::bit_cast<double>(0x3e444a53a722b83b));
}

// below it the sine is x in radians
template <typename Real>
constexpr Real SMALL_ANGLE = sizeof(Real) == 4 ? 0x1p-5 : 0x1p-19;

// the whole degrees of x, from 0 to 360, if they are a multiple of step,
// else -1
template <typename Real>
int whole_degrees(Real x, int step) {
  auto n = static_cast<int>(x);
  return static_cast<Real>(n) == x and n % step == 0 ? n : -1;
}

// Whether the function itself is taken of an angle from 0 to 90, not the
// other one of its complement; mirrored: the angle was between 90 and 180.
template <typename Real>
bool use_same(Real x, bool mirrored) {
  return mirrored ? x < 45 : x <= 45;
}

template <typename Real>
Real sine_degrees(Real x) {
  if (not s::isfinite(x)) return x - x;
  Real size = s::fabs(x);
  if (size < SMALL_ANGLE<Real>) return radians(x);
  Real sign = s::copysign(Real(1), x);
  size = s::fmod(size, Real(360));
  if (int n = whole_degrees(size, 30); n >= 0) {
    if (n % 180 == 0) return n == 180 ? -sign * 0 : sign * 0;
    if (n > 180) sign = -sign;
    if (n % 90 == 0) return sign;
    return sign * (n % 60 == 0 ? Real(0x1.bb67ae8584caap-1) : Real(0.5));
  }
  if (size > 180) {
    sign = -sign;
    size -= 180;
  }
  bool falling = size > 90;
  if (falling) size = 180 - size;
  return sign * (use_same(size, falling) ? s::sin(radians(size))
                                         : s::cos(radians(90 - size)));
}

template <typename Real>
Real cosine_degrees(Real x) {
  if (not s::isfinite(x)) return x - x;
  Real size = s::fabs(x);
  constexpr Real SMALL = sizeof(Real) == 4 ? 0x1p-7 : 0x1p-21;
  if (size <= SMALL) return 1;
  size = s::fmod(size, Real(360));
  if (int n = whole_degrees(size, 30); n >= 0) {
    if (n > 180) n = 360 - n;
    if (n == 90) return 0;
    Real sign = n > 90 ? -1 : 1;
    if (n % 180 == 0) return sign;
    return sign * (n % 60 == 0 ? Real(0.5) : Real(0x1.bb67ae8584caap-1));
  }
  bool negative = size > 180;
  if (negative) size -= 180;
  bool falling = size > 90;
  if (falling) size = 180 - size;
  Real value = use_same(size, falling) ? s::cos(radians(size))
                                       : s::sin(radians(90 - size));
  return negative != falling ? -value : value;
}

template <typename Real>
Real tangent_degrees(Real x) {
  if (not s::isfinite(x)) return x - x;
  Real size = s::fabs(x);
  if (size < SMALL_ANGLE<Real>) return radians(x);
  Real sign = s::copysign(Real(1), x);
  size = s::fmod(size, Real(360));
  if (int n = whole_degrees(size, 45); n >= 0) {
    if (n % 180 == 0) return sign * 0;
    if (n % 90 == 0)
      return sign * (n == 90 ? 1 : -1) * s::numeric_limits<Real>::infinity();
    return n % 180 == 45 ? sign : -sign;
  }
  if (size > 270 or (size > 90 and size <= 180)) {
    sign = -sign;
    size = (size > 180 ? 360 : 180) - size;
  } else if (size > 180) {
    size -= 180;
  }
  return sign * s::tan(radians(size));
}

// degrees in a radian; the REAL*4 constant is cut off, not rounded
template <typename Real>
constexpr Real DEGREES = sizeof(Real) == 4 ? Real(0x1.ca5dcp+5)
                                           : Real(0x1.ca5dc1a63c1f8p+5);
template <typename Real>
constexpr Real HALF_PI = Real(0x1.921fb54442d18p+0);

// ------------------------------------------------------------------
// bits
// ------------------------------------------------------------------

template <typename Int>
constexpr s::int64_t BITS = 8 * sizeof(Int);
// the register the shift instructions work on, which take the count modulo
// its size
template <typename Int>
using Register = s::conditional_t<sizeof(Int) == 8, s::uint64_t, s::uint32_t>;
template <typename Int>
using Unsigned = s::make_unsigned_t<Int>;

template <typename Word>
Word shifted_left(Word a, s::int64_t n) {
  return a << (static_cast<s::uint64_t>(n) % (8 * sizeof(Word)));
}
template <typename Word>
Word shifted_right(Word a, s::int64_t n) {
  return a >> (static_cast<s::uint64_t>(n) % (8 * sizeof(Word)));
}

template <typename Int>
Int shift_left(Int a, s::int64_t n) {
  if (n >= BITS<Int>) return 0;
  return static_cast<Int>(shifted_left(static_cast<Register<Int>>(a), n));
}

template <typename Int>
Int shift_right(Int a, s::int64_t n) {
  if (n >= BITS<Int>) return 0;
  return static_cast<Int>(shifted_right(
      static_cast<Register<Int>>(static_cast<Unsigned<Int>>(a)), n));
}

template <typename Int>
Int shift_right_signed(Int a, s::int64_t n) {
  if (n >= BITS<Int>) return a < 0 ? -1 : 0;
  return static_cast<Int>(shifted_right(
      static_cast<s::make_signed_t<Register<Int>>>(a), n));
}

template <typename Int>
Int shift(Int a, s::int64_t n) {
  if (n <= -BITS<Int> or n >= BITS<Int>) return 0;
  return n >= 0 ? shift_left(a, n) : shift_right(a, -n);
}

// the lowest size bits of a rotated to the left by n
template <typename Int>
Int rotate(Int a, s::int64_t n, s::int64_t size) {
  using Word = Register<Int>;
  if (n < 0) n = wrap_add(n, size);
  if (n == 0 or n == size) return a;
  auto word = static_cast<Word>(a);
  Word mask = size == BITS<Word> ? ~Word{0} : ~shifted_left(~Word{0}, size);
  Word bits = word & mask;
  return static_cast<Int>((word & ~mask) | (shifted_left(bits, n) & mask) |
                          shifted_right(bits, wrap_sub(size, n)));
}

// ISHFTC without SIZE: a count of more than the bits of an INTEGER*1 or *2
// moves them out of the register's part that is kept
template <typename Int>
Int rotate_all(Int a, s::int64_t n) {
  auto word = static_cast<Register<Int>>(a);
  auto low = static_cast<Register<Int>>(static_cast<Unsigned<Int>>(a));
  s::int64_t left = n > 0 ? n : n & (BITS<Int> - 1);
  s::int64_t right = n > 0 ? wrap_sub(0, n) & (BITS<Int> - 1)
                           : wrap_sub(0, n);
  return static_cast<Int>(shifted_left(word, left) |
                          shifted_right(low, right));
}

template <typename Int>
Int bit_field(Int a, s::int64_t at, s::int64_t size) {
  using Word = Register<Int>;
  auto part = static_cast<Word>(shifted_right(
      static_cast<s::make_signed_t<Word>>(a), at));
  Word mask = size >= BITS<Int> ? ~Word{0} : ~shifted_left(~Word{0}, size);
  return static_cast<Int>(part & mask);
}

template <typename Int>
Int single_bit(s::int64_t n) {
  return static_cast<Int>(shifted_left(Register<Int>{1}, n));
}

// MVBITS: to with size bits of from, from bit from_at on, at to_at
template <typename Int>
Int moved_bits(
    Int from,
    s::int64_t from_at,
    s::int64_t size,
    Int to,
    s::int64_t to_at)
{
  using Word = Register<Int>;
  Word mask = size >= BITS<Int> ? ~Word{0} : ~shifted_left(~Word{0}, size);
  Word bits = shifted_right(
      static_cast<Word>(static_cast<Unsigned<Int>>(from)), from_at) & mask;
  return static_cast<Int>(
      (static_cast<Word>(to) & ~shifted_left(mask, to_at)) |
      shifted_left(bits, to_at));
}

template <typename Int>
Int double_shift_left(Int a, Int b, s::int64_t n) {
  if (n == 0) return a;
  if (n == BITS<Int>) return b;
  return static_cast<Int>(
      shifted_left(static_cast<Register<Int>>(a), n) |
      shifted_right(static_cast<Register<Int>>(static_cast<Unsigned<Int>>(b)),
                    wrap_sub(BITS<Int>, n)));
}

template <typename Int>
Int left_mask(s::int64_t n) {
  if (n == 0) return 0;
  constexpr s::int64_t WORD_BITS = BITS<Register<Int>>;
  if constexpr (sizeof(Int) < 4)
    return static_cast<Int>(shifted_left(~Register<Int>{0},
                                         wrap_sub(BITS<Int>, n)));
  return static_cast<Int>(shifted_left(~Register<Int>{0},
                                       wrap_sub(WORD_BITS, n)));
}

template <typename Int>
Int right_mask(s::int64_t n) {
  if (n == BITS<Int>) return -1;
  return static_cast<Int>(~shifted_left(~Register<Int>{0}, n));
}

// ------------------------------------------------------------------
// characters
// ------------------------------------------------------------------

// of CHAR: every character once
constexpr s::array<char, 256> CHARACTERS = [] {
  s::array<char, 256> all{};
  for (s::size_t i = 0; i < all.size(); ++i)
    all[i] = static_cast<char>(i);
  return all;
}();

s::string_view character(s::int64_t n) {
  return {&CHARACTERS[static_cast<unsigned char>(n)], 1};
}

s::int64_t position(s::size_t at) {
  return at == s::string_view::npos ? 0 : static_cast<s::int64_t>(at) + 1;
}

s::string_view adjusted(NativeEnv& env, s::string_view text, bool left) {
  s::string_view kept = without_blanks(text);
  if (left) {
    kept = text;
    while (kept.starts_with(' '))
      kept.remove_prefix(1);
  }
  char* to = env.native_text(text.size());
  s::memset(to, ' ', text.size());
  s::copy(kept.begin(), kept.end(),
          left ? to : to + (text.size() - kept.size()));
  return {to, text.size()};
}

// text up to size, or with characters fill after it
s::string_view resized(
    NativeEnv& env,
    s::string_view text,
    s::size_t size,
    char fill)
{
  if (text.size() >= size) return text.substr(0, size);
  char* to = env.native_text(size);
  s::copy(text.begin(), text.end(), to);
  s::memset(to + text.size(), fill, size - text.size());
  return {to, size};
}

s::string_view repeated(NativeEnv& env, s::string_view text, s::int64_t n) {
  if (n < 0)
    env.native_error("the number of copies in REPEAT is negative (" +
                     s::to_string(n) + ")");
  s::size_t size = 0;
  if (__builtin_mul_overflow(text.size(), static_cast<s::uint64_t>(n),
                             &size) or
      size > UINT32_MAX)
    env.native_error("the result of REPEAT is too long");
  char* to = env.native_text(size);
  if (text.size() == 1) s::memset(to, text.front(), size);
  else
    for (s::size_t at = 0; at < size; at += text.size())
      s::memcpy(to + at, text.data(), text.size());
  return {to, size};
}

// MAX and MIN: the first of equal texts, and blanks up to the longer one's
// length
template <bool MAXIMUM>
s::string_view extreme_text(
    NativeEnv& env,
    s::string_view a,
    s::string_view b)
{
  int order = compare_text(b, a);
  s::string_view best = (MAXIMUM ? order > 0 : order < 0) ? b : a;
  return resized(env, best, s::max(a.size(), b.size()), ' ');
}

// TRANSFER to a CHARACTER value, and the address of the bytes of another
// one; zero bytes follow those of a shorter value.
s::string_view transfer_text(
    NativeEnv& env,
    s::int64_t size,
    s::string_view from)
{
  auto length = static_cast<s::size_t>(s::max<s::int64_t>(size, 0));
  // the bytes may be those of a cell that the next TRANSFER uses
  char* to = env.native_text(length);
  s::string_view kept = from.substr(0, length);
  s::copy(kept.begin(), kept.end(), to);
  s::memset(to + kept.size(), 0, length - kept.size());
  return {to, length};
}

s::int64_t transfer_value(
    NativeEnv& env,
    s::string_view from,
    s::int64_t size)
{
  s::string_view bytes =
      resized(env, from, static_cast<s::size_t>(size), '\0');
  return static_cast<s::int64_t>(
      reinterpret_cast<s::uintptr_t>(bytes.data()));
}

// SELECTED_CHAR_KIND
s::int64_t character_kind(s::string_view name) {
  s::string upper(without_blanks(name));
  s::ranges::transform(upper, upper.begin(), [](char c) {
    return c >= 'a' and c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
  });
  if (upper == "ASCII" or upper == "DEFAULT") return 1;
  return upper == "ISO_10646" ? 4 : -1;
}

// SPLIT: moves pos to the next character of text that is in set, or to the
// one before.
void next_separator(
    NativeEnv& env,
    s::string_view text,
    s::string_view set,
    Target pos,
    bool back)
{
  s::int64_t from = pos.integer();
  auto length = static_cast<s::int64_t>(text.size());
  if (back ? from < 1 or from > length + 1 : from < 0 or from > length)
    env.native_error("POS of SPLIT must be from " +
                     s::string(back ? "1 to the length of STRING + 1"
                                    : "0 to the length of STRING") +
                     ", not " + s::to_string(from) + " with a length of " +
                     s::to_string(length));
  if (back) {
    s::string_view before = text.substr(0, static_cast<s::size_t>(from - 1));
    return pos.set_integer(position(before.find_last_of(set)));
  }
  s::size_t at = text.find_first_of(set, static_cast<s::size_t>(from));
  pos.set_integer(at == s::string_view::npos ? length + 1 : position(at));
}

// ------------------------------------------------------------------
// arrays: the address of the first element and the number of elements
// ------------------------------------------------------------------

template <typename T>
T element(s::int64_t address, s::int64_t i) {
  return load_as<T>(reinterpret_cast<const unsigned char*>(address) +
                    i * static_cast<s::int64_t>(sizeof(T)));
}

template <typename T>
T add(T a, T b) {
  if constexpr (s::is_integral_v<T>) return static_cast<T>(wrap_add(a, b));
  else return a + b;
}
template <typename T>
T multiply(T a, T b) {
  if constexpr (s::is_integral_v<T>) return static_cast<T>(wrap_mul(a, b));
  else return a * b;
}

template <typename T>
T array_sum(s::int64_t address, s::int64_t count) {
  T sum{};
  for (s::int64_t i = 0; i < count; ++i)
    sum = add(sum, element<T>(address, i));
  return sum;
}

template <typename T>
T array_product(s::int64_t address, s::int64_t count) {
  T product{};
  if constexpr (s::is_arithmetic_v<T>) product = 1;
  else product.re = 1;
  for (s::int64_t i = 0; i < count; ++i)
    product = multiply(product, element<T>(address, i));
  return product;
}

// NaNs do not count, unless all elements are; the largest or smallest value
// of an empty array is the other end of the type's range.
template <typename T, bool MAXIMUM>
T array_extreme(s::int64_t address, s::int64_t count) {
  using Limits = s::numeric_limits<T>;
  if (count == 0) return MAXIMUM ? Limits::lowest() : Limits::max();
  s::int64_t i = 0;
  T best = element<T>(address, 0);
  if constexpr (s::is_floating_point_v<T>)
    while (s::isnan(best) and i + 1 < count)
      best = element<T>(address, ++i);
  for (++i; i < count; ++i) {
    T v = element<T>(address, i);
    if (MAXIMUM ? v > best : v < best) best = v;
  }
  return best;
}

// Which elements a reduction looks at: those whose LOGICAL*1 value in the
// mask is .TRUE., or all if there is none.
struct Selection {
  Selection(NativeEnv& env, s::int64_t of, s::int64_t mask, s::int64_t size)
      : address(mask), count(of)
  {
    if (mask != 0 and size != of)
      env.native_error("the array and its mask have " + s::to_string(of) +
                       " and " + s::to_string(size) + " elements");
  }
  // the first selected element from i on, or count
  s::int64_t next(s::int64_t i) const {
    if (address == 0) return i;
    while (i < count and element<s::int8_t>(address, i) == 0) ++i;
    return i;
  }

  s::int64_t address;
  s::int64_t count;
};

// The number of the first element, or of the last one, that no other is
// larger or smaller than; that of the first one if all are NaN, 0 if there
// are none.
template <typename T, bool MAXIMUM>
s::int64_t extreme_position(
    NativeEnv& env,
    s::int64_t address,
    s::int64_t count,
    s::int64_t mask,
    s::int64_t size,
    bool back)
{
  Selection selected(env, count, mask, size);
  s::int64_t i = selected.next(0);
  if (i >= count) return 0;
  s::int64_t found = i;
  T best = element<T>(address, i);
  while ((i = selected.next(i + 1)) < count) {
    T v = element<T>(address, i);
    if ((MAXIMUM ? v > best : v < best) or (back and v == best) or
        (best != best and v == v)) {
      best = v;
      found = i;
    }
  }
  return found + 1;
}

// the same for texts of length characters
s::string_view text_element(
    s::int64_t address,
    s::int64_t i,
    s::int64_t length)
{
  return {reinterpret_cast<const char*>(address + i * length),
          static_cast<s::size_t>(length)};
}

template <bool MAXIMUM>
s::int64_t extreme_text_position(
    NativeEnv& env,
    s::int64_t address,
    s::int64_t count,
    s::int64_t length,
    s::int64_t mask,
    s::int64_t size,
    bool back)
{
  Selection selected(env, count, mask, size);
  s::int64_t found = selected.next(0);
  if (found >= count) return 0;
  s::int64_t i = found;
  while ((i = selected.next(i + 1)) < count) {
    int order = compare_text(text_element(address, i, length),
                             text_element(address, found, length));
    if ((MAXIMUM ? order > 0 : order < 0) or (back and order == 0)) found = i;
  }
  return found + 1;
}

// MAXVAL and MINVAL; without elements the smallest or largest characters
template <bool MAXIMUM>
s::string_view array_extreme_text(
    NativeEnv& env,
    s::int64_t address,
    s::int64_t count,
    s::int64_t length)
{
  s::int64_t at = extreme_text_position<MAXIMUM>(env, address, count, length,
                                                 0, 0, false);
  if (at != 0) return text_element(address, at - 1, length);
  auto size = static_cast<s::size_t>(length);
  char* to = env.native_text(size);
  s::memset(to, MAXIMUM ? 0 : UCHAR_MAX, size);
  return {to, size};
}

// The number of the first or last value that is not 0.
s::int64_t true_position(s::int64_t address, s::int64_t count, bool back) {
  for (s::int64_t i = 0; i < count; ++i) {
    s::int64_t at = back ? count - 1 - i : i;
    if (element<s::int8_t>(address, at) != 0) return at + 1;
  }
  return 0;
}

// Without overflow of the squares, in the steps of gfortran's code.
template <typename Real>
Real euclidean_norm(s::int64_t address, s::int64_t count) {
  Real scale = 1;
  Real sum = 0;
  for (s::int64_t i = 0; i < count; ++i) {
    Real size = s::fabs(element<Real>(address, i));
    if (size == 0) continue;
    bool larger = size > scale;
    Real ratio = larger ? scale / size : size / scale;
    Real square = ratio * ratio;
    if (larger) {
      square = sum * square;
      sum = 1;
      scale = size;
    }
    sum += square;
  }
  return scale * s::sqrt(sum);
}

// DIM of an array with one dimension
void check_dimension(NativeEnv& env, s::int64_t dim) {
  if (dim != 1)
    env.native_error("the array has no dimension " + s::to_string(dim));
}

template <typename T>
s::int64_t array_count(s::int64_t address, s::int64_t count) {
  s::int64_t found = 0;
  for (s::int64_t i = 0; i < count; ++i)
    found += element<T>(address, i) != 0;
  return found;
}

template <typename T>
T dot_product(
    NativeEnv& env,
    s::int64_t a,
    s::int64_t count,
    s::int64_t b,
    s::int64_t other)
{
  if (count != other)
    env.native_error("the arrays of DOT_PRODUCT have " +
                     s::to_string(count) + " and " + s::to_string(other) +
                     " elements");
  T sum{};
  for (s::int64_t i = 0; i < count; ++i)
    sum = add(sum, multiply(element<T>(a, i), element<T>(b, i)));
  return sum;
}

s::int32_t dot_product_logical(
    NativeEnv& env,
    s::int64_t a,
    s::int64_t count,
    s::int64_t b,
    s::int64_t other)
{
  if (count != other)
    return dot_product<s::int32_t>(env, a, count, b, other);
  for (s::int64_t i = 0; i < count; ++i)
    if (element<s::int32_t>(a, i) != 0 and element<s::int32_t>(b, i) != 0)
      return 1;
  return 0;
}

template <typename Real>
Complex<Real> dot_product_complex(
    NativeEnv& env,
    s::int64_t a,
    s::int64_t count,
    s::int64_t b,
    s::int64_t other)
{
  if (count != other)
    return dot_product<Complex<Real>>(env, a, count, b, other);
  Complex<Real> sum{};
  for (s::int64_t i = 0; i < count; ++i) {
    Complex<Real> left = element<Complex<Real>>(a, i);
    left.im = -left.im;
    sum = sum + left * element<Complex<Real>>(b, i);
  }
  return sum;
}

// ------------------------------------------------------------------
// random numbers and time
// ------------------------------------------------------------------

constexpr s::uint64_t RANDOM_FACTOR = 16807;
constexpr s::uint64_t RANDOM_MODULUS = 2147483647;

// 0: the next number; 1: starts again; others: a new start
s::int32_t random_integer(NativeEnv& env, s::int32_t flag) {
  if (flag != 0 and flag != 1)
    env.random = static_cast<s::uint64_t>(s::int64_t{flag});
  else if (flag == 1)
    env.random = NativeEnv::RANDOM_START;
  env.random = env.random * RANDOM_FACTOR % RANDOM_MODULUS;
  return static_cast<s::int32_t>(env.random);
}

float random_real(NativeEnv& env, s::int32_t flag) {
  auto n = static_cast<s::uint32_t>(random_integer(env, flag) - 1);
  return static_cast<float>(n & 0xFFFFFE00U) * 0x1p-31F;
}

struct Times {
  double user;
  double system;
};

Times used_times() {
  rusage usage{};
  getrusage(RUSAGE_SELF, &usage);
  auto seconds = [](timeval t) {
    return static_cast<double>(t.tv_sec) +
           1e-6 * static_cast<double>(t.tv_usec);
  };
  return {seconds(usage.ru_utime), seconds(usage.ru_stime)};
}

template <typename Real>
Real used_time() {
  Times now = used_times();
  return static_cast<Real>(now.user + now.system);
}

// Stores two times in the array that the Ref in slots a and b stands for,
// and returns their sum.
float store_times(NativeEnv& env, Times times, s::int64_t a, s::int64_t b) {
  if (static_cast<s::uint32_t>(b) < 2 * sizeof(float))
    env.native_error("the array for the times has less than 2 elements");
  auto user = static_cast<float>(times.user);
  auto system = static_cast<float>(times.system);
  auto* to = reinterpret_cast<unsigned char*>(a);
  store_as(to, user);
  store_as(to + sizeof(float), system);
  return user + system;
}

float time_since_last(NativeEnv& env, s::int64_t a, s::int64_t b) {
  Times now = used_times();
  Times passed{now.user - env.last_time[0], now.system - env.last_time[1]};
  env.last_time[0] = now.user;
  env.last_time[1] = now.system;
  return store_times(env, passed, a, b);
}

// what: 0 the count, 1 counts per second, 2 the largest count
template <typename Int, s::int64_t RATE>
Int system_clock(s::int64_t what) {
  constexpr Int MAX = s::numeric_limits<Int>::max();
  if (what == 1) return static_cast<Int>(RATE);
  if (what == 2) return MAX;
  auto since = s::chrono::steady_clock::now().time_since_epoch();
  auto ns = s::chrono::duration_cast<s::chrono::nanoseconds>(since).count();
  return static_cast<Int>(ns / (1'000'000'000 / RATE) & MAX);
}

// ------------------------------------------------------------------
// kinds
// ------------------------------------------------------------------

s::int64_t integer_kind(s::int64_t digits) {
  if (digits > 38) return -1;
  return digits <= 2 ? 1 : digits <= 4 ? 2 : digits <= 9 ? 4
       : digits <= 18 ? 8 : 16;
}

s::int64_t logical_kind(s::int64_t bits) {
  return bits <= 8 ? 1 : bits <= 16 ? 2 : bits <= 32 ? 4 : bits <= 64 ? 8
       : bits <= 128 ? 16 : -1;
}

s::int64_t real_kind(s::int64_t digits, s::int64_t range, s::int64_t radix) {
  if (radix != 0 and radix != 2) return -5;
  auto kind = [](s::int64_t n, int one, int two, int four) {
    return n <= one ? 4 : n <= two ? 8 : n <= four ? 16 : 0;
  };
  int by_digits = kind(digits, 6, 15, 33);
  int by_range = kind(range, 37, 307, 4931);
  if (by_digits == 0 or by_range == 0)
    return by_digits != 0 ? -2 : by_range != 0 ? -1 : -3;
  return s::max(by_digits, by_range);
}

// ------------------------------------------------------------------
// from C++ functions to natives
// ------------------------------------------------------------------

// how a value of type T lies in slots
template <typename T>
constexpr s::size_t SLOTS =
    s::is_same_v<T, Target> ? 3
    : s::is_same_v<T, Complex<double>> or
          s::is_same_v<T, s::string_view> ? 2 : 1;

// The variable or array of three slots, see Target. What it stands for may be
// smaller than the reference says: a dummy argument's actual one.
Target target_at(NativeEnv& env, const Slot* at) {
  if (at[0] == 0) return {};
  s::int64_t form = slot_int(at[2]);
  s::int64_t size = form % Target::COUNTED;
  s::int64_t needed = form / Target::LEAST;
  Target target{reinterpret_cast<unsigned char*>(
                    static_cast<s::uintptr_t>(at[0])), 1, size};
  if ((form & Target::COUNTED) != 0) {
    target.count = slot_int(at[1]);
  } else {
    Ref ref = s::bit_cast<Ref>(s::array<Slot, 2>{at[0], at[1]});
    if (size == 0) target.size = ref.length;
    if (target.size > ref.extent)
      env.native_error("an argument of the intrinsic is smaller than its "
                       "type");
    if (needed != 0) target.count = ref.extent / size;
  }
  if (target.count < needed)
    env.native_error("an array argument of the intrinsic has " +
                     s::to_string(target.count) + " elements, but " +
                     s::to_string(needed) + " are needed");
  return target;
}

template <typename T>
T get(NativeEnv& env, const Slot* at) {
  if constexpr (s::is_same_v<T, Target>) return target_at(env, at);
  else if constexpr (s::is_same_v<T, float>) return slot_r4(*at);
  else if constexpr (s::is_same_v<T, double>) return slot_r8(*at);
  else if constexpr (s::is_same_v<T, Complex<float>>) return slot_c8(*at);
  else if constexpr (s::is_same_v<T, Complex<double>>)
    return {slot_r8(at[0]), slot_r8(at[1])};
  else if constexpr (s::is_same_v<T, s::string_view>)
    return {reinterpret_cast<const char*>(static_cast<s::uintptr_t>(at[0])),
            static_cast<s::size_t>(at[1])};
  else return static_cast<T>(*at);
}

template <typename T>
void put(Slot* at, T value) {
  if constexpr (s::is_same_v<T, Complex<double>>) {
    at[0] = to_slot(value.re);
    at[1] = to_slot(value.im);
  } else if constexpr (s::is_same_v<T, s::string_view>) {
    at[0] = static_cast<Slot>(reinterpret_cast<s::uintptr_t>(value.data()));
    at[1] = static_cast<Slot>(value.size());
  } else if constexpr (s::is_integral_v<T> and not s::is_same_v<T, bool>) {
    at[0] = to_slot(static_cast<s::int64_t>(value));
  } else {
    at[0] = to_slot(value);
  }
}

// the first slot of argument number at
template <typename... Args>
constexpr s::size_t slot_of(s::size_t at) {
  s::size_t sizes[] = {SLOTS<Args>..., 0};
  s::size_t sum = 0;
  for (s::size_t i = 0; i < at; ++i)
    sum += sizes[i];
  return sum;
}

template <auto F, bool ENV, typename Result, typename... Args>
void call_native(NativeEnv& env, Slot* at) {
  auto apply = [&]<s::size_t... I>(s::index_sequence<I...>) -> Result {
    if constexpr (ENV)
      return F(env, get<Args>(env, at + slot_of<Args...>(I))...);
    else return F(get<Args>(env, at + slot_of<Args...>(I))...);
  };
  if constexpr (s::is_void_v<Result>)
    apply(s::index_sequence_for<Args...>{});
  else
    put<Result>(at, apply(s::index_sequence_for<Args...>{}));
}

template <typename Result, typename... Args>
constexpr Native described(
    void (*call)(NativeEnv&, Slot*),
    IF function,
    FunType type,
    FunType result,
    Op op)
{
  s::size_t pushes = 0;
  if constexpr (not s::is_void_v<Result>) pushes = SLOTS<Result>;
  return Native{call, type, result, op,
                static_cast<s::uint8_t>(slot_of<Args...>(sizeof...(Args))),
                static_cast<s::uint8_t>(pushes), function};
}

// The native that calls F, a function or a lambda without captures.
template <auto F>
constexpr Native native(
    IF function,
    FunType type,
    FunType result = FunType(TY::UNKNOWN),
    Op op = Op::NATIVE)
{
  return []<typename Result, typename... Args>(
      Result (*)(Args...), IF f, FunType t, FunType r, Op o) {
    return described<Result, Args...>(
        call_native<F, false, Result, Args...>, f, t, r, o);
  }(F, function, type, result, op);
}

template <auto F>
constexpr Native env_native(
    IF function,
    FunType type,
    FunType result = FunType(TY::UNKNOWN),
    Op op = Op::NATIVE)
{
  return []<typename Result, typename... Args>(
      Result (*)(NativeEnv&, Args...), IF f, FunType t, FunType r, Op o) {
    return described<Result, Args...>(
        call_native<F, true, Result, Args...>, f, t, r, o);
  }(F, function, type, result, op);
}

constexpr FunType NONE(TY::VOID);
constexpr FunType INT(TY::INTEGER, 0);
constexpr FunType I1(TY::INTEGER, 1);
constexpr FunType I2(TY::INTEGER, 2);
constexpr FunType I4(TY::INTEGER, 4);
constexpr FunType I8(TY::INTEGER, 8);
constexpr FunType R4(TY::REAL);
constexpr FunType R8(TY::DOUBLE);
constexpr FunType C8(TY::COMPLEX, 8);
constexpr FunType C16(TY::COMPLEX, 16);
constexpr FunType L4(TY::LOGICAL);
constexpr FunType TEXT(TY::CHARACTER, VT::VARLEN);

__extension__ typedef float _Complex ComplexFloat;
__extension__ typedef double _Complex ComplexDouble;

// expression of x (and y) for REAL*4 and REAL*8
#define F77I_REAL(name, expression)                                           \
  native<+[](float x) -> float { return expression; }>(IF::name, R4),         \
  native<+[](double x) -> double { return expression; }>(IF::name, R8),
#define F77I_REAL2(name, expression)                                          \
  native<+[](float x, float y) -> float { return expression; }>(IF::name,     \
                                                                R4),          \
  native<+[](double x, double y) -> double { return expression; }>(IF::name,  \
                                                                   R8),
// the same with x as REAL*8 for both, the value rounded
#define F77I_HALF_TURNS(name, expression)                                     \
  native<+[](float number) {                                                  \
    double x = number;                                                        \
    return static_cast<float>(expression);                                    \
  }>(IF::name, R4),                                                           \
  native<+[](double x) -> double { return expression; }>(IF::name, R8),
// to INTEGER, of the kind Int
#define F77I_REAL_TO_INT(name, expression)                                    \
  F77I_REAL_TO(name, s::int32_t, I4, expression)                              \
  F77I_REAL_TO(name, s::int64_t, I8, expression)                              \
  F77I_REAL_TO(name, s::int16_t, I2, expression)                              \
  F77I_REAL_TO(name, s::int8_t, I1, expression)
#define F77I_REAL_TO(name, kind, result, expression)                          \
  native<+[](float x) { using Int = kind; return expression; }>(IF::name, R4, \
                                                                result),      \
  native<+[](double x) { using Int = kind; return expression; }>(             \
      IF::name, R8, result),
// a function of the C library
#define F77I_COMPLEX(name, function)                                          \
  native<+[](Complex<float> z) {                                              \
    return s::bit_cast<Complex<float>>(                                       \
        ComplexFloat(__builtin_##function##f(s::bit_cast<ComplexFloat>(z)))); \
  }>(IF::name, C8),                                                           \
  native<+[](Complex<double> z) {                                             \
    return s::bit_cast<Complex<double>>(                                      \
        ComplexDouble(__builtin_##function(s::bit_cast<ComplexDouble>(z))));  \
  }>(IF::name, C16),
// a function template for the INTEGER kinds; the rest are result and Op
#define F77I_INTS(name, function, ...)                                        \
  native<+function<s::int8_t>>(IF::name, I1 __VA_OPT__(,) __VA_ARGS__),       \
  native<+function<s::int16_t>>(IF::name, I2 __VA_OPT__(,) __VA_ARGS__),      \
  native<+function<s::int32_t>>(IF::name, I4 __VA_OPT__(,) __VA_ARGS__),      \
  native<+function<s::int64_t>>(IF::name, I8 __VA_OPT__(,) __VA_ARGS__),
#define F77I_ARRAYS(name, function)                                           \
  F77I_INTS(name, function)                                                   \
  native<+function<float>>(IF::name, R4),                                     \
  native<+function<double>>(IF::name, R8),

#define F77I_LOCATIONS(name, maximum)                                         \
  env_native<+extreme_position<s::int8_t, maximum>>(IF::name, I1, I8),        \
  env_native<+extreme_position<s::int16_t, maximum>>(IF::name, I2, I8),       \
  env_native<+extreme_position<s::int32_t, maximum>>(IF::name, I4, I8),       \
  env_native<+extreme_position<s::int64_t, maximum>>(IF::name, I8, I8),       \
  env_native<+extreme_position<float, maximum>>(IF::name, R4, I8),            \
  env_native<+extreme_position<double, maximum>>(IF::name, R8, I8),           \
  env_native<+extreme_text_position<maximum>>(IF::name, TEXT, I8),
#define F77I_LOGICALS(name, expression)                                       \
  F77I_LOGICAL(name, s::int32_t, 4, expression)                               \
  F77I_LOGICAL(name, s::int8_t, 1, expression)                                \
  F77I_LOGICAL(name, s::int16_t, 2, expression)                               \
  F77I_LOGICAL(name, s::int64_t, 8, expression)
#define F77I_LOGICAL(name, kind, size, expression)                            \
  native<+[](s::int64_t address, s::int64_t count) {                          \
    s::int64_t found = array_count<kind>(address, count);                     \
    return expression;                                                        \
  }>(IF::name, FunType(TY::LOGICAL, size), name##_RESULT),

constexpr FunType ALL_RESULT = L4;
constexpr FunType ANY_RESULT = L4;
constexpr FunType COUNT_RESULT = I4;
constexpr FunType PARITY_RESULT = L4;

template <typename Int>
Int absolute(Int a) {
  return static_cast<Int>(a < 0 ? wrap_sub(0, a) : a);
}
template <typename Int>
Int with_sign(Int a, Int b) {
  return static_cast<Int>((a < 0) != (b < 0) ? wrap_sub(0, a) : a);
}
template <typename Int>
Int difference(Int a, Int b) {
  auto d = static_cast<Int>(wrap_sub(a, b));
  return d < 0 ? 0 : d;
}
// DIM in constants: DIM(-2147483647, 5) is 0, and not what is left when the
// difference has wrapped around, which gfortran's code gives at run time.
template <typename Int>
Int exact_difference(Int a, Int b) {
  return a > b ? static_cast<Int>(wrap_sub(a, b)) : Int{0};
}
template <typename Int>
Int bit_set(Int a, s::int64_t n) {
  return static_cast<Int>(a | single_bit<Int>(n));
}
template <typename Int>
Int bit_cleared(Int a, s::int64_t n) {
  return static_cast<Int>(a & ~single_bit<Int>(n));
}
template <typename Int>
bool bit_test(Int a, s::int64_t n) {
  return (bit_field(a, n, BITS<Int>) & 1) != 0;
}
template <typename Int>
s::int64_t bit_count(Int a) {
  return s::popcount(static_cast<Unsigned<Int>>(a));
}
template <typename Int>
s::int64_t bit_parity(Int a) {
  return bit_count(a) % 2;
}
template <typename Int>
s::int64_t leading_zeros(Int a) {
  return s::countl_zero(static_cast<Unsigned<Int>>(a));
}
template <typename Int>
s::int64_t trailing_zeros(Int a) {
  return s::countr_zero(static_cast<Unsigned<Int>>(a));
}
template <typename Int>
Int double_shift_right(Int a, Int b, s::int64_t n) {
  return double_shift_left(a, b, wrap_sub(BITS<Int>, n));
}
template <typename T>
T array_maximum(s::int64_t address, s::int64_t count) {
  return array_extreme<T, true>(address, count);
}
template <typename T>
T array_minimum(s::int64_t address, s::int64_t count) {
  return array_extreme<T, false>(address, count);
}

template <typename Int, auto combine>
Int array_bits(s::int64_t address, s::int64_t count, Int start) {
  for (s::int64_t i = 0; i < count; ++i)
    start = static_cast<Int>(combine(start, element<Int>(address, i)));
  return start;
}
template <typename Int>
Int array_and(s::int64_t address, s::int64_t count) {
  return array_bits<Int, s::bit_and<>{}>(address, count, Int{-1});
}
template <typename Int>
Int array_or(s::int64_t address, s::int64_t count) {
  return array_bits<Int, s::bit_or<>{}>(address, count, Int{0});
}
template <typename Int>
Int array_xor(s::int64_t address, s::int64_t count) {
  return array_bits<Int, s::bit_xor<>{}>(address, count, Int{0});
}

s::int64_t remainder(NativeEnv& env, s::int64_t a, s::int64_t b) {
  if (b == 0) env.native_error("integer division by zero");
  return wrap_mod(a, b);
}

s::int64_t floor_modulo(NativeEnv& env, s::int64_t a, s::int64_t b) {
  s::int64_t rest = remainder(env, a, b);
  return rest != 0 and (rest < 0) != (b < 0) ? rest + b : rest;
}

constexpr Native NATIVES[] = {
  // of any kind: the arguments' bits beyond it are their sign
  native<+[](s::int64_t a, s::int64_t b) { return s::max(a, b); }>(
      IF::MAX, INT, INT, Op::MAX_I),
  native<+[](s::int64_t a, s::int64_t b) { return s::min(a, b); }>(
      IF::MIN, INT, INT, Op::MIN_I),
  native<+[](s::int64_t a, s::int64_t b) { return a & b; }>(
      IF::IAND, INT, INT, Op::AND_I),
  native<+[](s::int64_t a, s::int64_t b) { return a | b; }>(
      IF::IOR, INT, INT, Op::OR_I),
  native<+[](s::int64_t a, s::int64_t b) { return a ^ b; }>(
      IF::IEOR, INT, INT, Op::XOR_I),
  native<+[](s::int64_t a) { return ~a; }>(IF::NOT, INT),
  native<+[](s::int64_t a, s::int64_t b, s::int64_t mask) {
    return (a & mask) | (b & ~mask);
  }>(IF::MERGE_BITS, INT),
  native<+[](s::int64_t a, s::int64_t b) {
    return static_cast<s::uint64_t>(a) >= static_cast<s::uint64_t>(b);
  }>(IF::BGE, INT, L4),
  native<+[](s::int64_t a, s::int64_t b) {
    return static_cast<s::uint64_t>(a) > static_cast<s::uint64_t>(b);
  }>(IF::BGT, INT, L4),
  native<+[](s::int64_t a, s::int64_t b) {
    return static_cast<s::uint64_t>(a) <= static_cast<s::uint64_t>(b);
  }>(IF::BLE, INT, L4),
  native<+[](s::int64_t a, s::int64_t b) {
    return static_cast<s::uint64_t>(a) < static_cast<s::uint64_t>(b);
  }>(IF::BLT, INT, L4),
  native<+[](s::int64_t a) { return a == -1; }>(IF::IS_IOSTAT_END, INT, L4),
  native<+[](s::int64_t a) { return a == -2; }>(IF::IS_IOSTAT_EOR, INT, L4),
  native<+integer_kind>(IF::SELECTED_INT_KIND, INT, I4),
  native<+real_kind>(IF::SELECTED_REAL_KIND, INT, I4),
  native<+character>(IF::CHAR, INT, TEXT),

  native<+absolute<s::int8_t>>(IF::ABS, I1),
  native<+absolute<s::int16_t>>(IF::ABS, I2),
  native<+absolute<s::int32_t>>(IF::ABS, I4, I4, Op::ABS_I4),
  native<+absolute<s::int64_t>>(IF::ABS, I8),
  F77I_INTS(SIGN, with_sign)
  F77I_INTS(DIM, difference)
  F77I_INTS(ISHFT, shift)
  F77I_INTS(SHIFTL, shift_left)
  F77I_INTS(SHIFTR, shift_right)
  F77I_INTS(RSHIFT, shift_right_signed)
  F77I_INTS(ISHFTC, rotate)
  F77I_INTS(ROTATE, rotate_all)
  F77I_INTS(IBITS, bit_field)
  F77I_INTS(IBSET, bit_set)
  F77I_INTS(IBCLR, bit_cleared)
  F77I_INTS(BTEST, bit_test, L4)
  F77I_INTS(MVBITS, moved_bits)
  F77I_INTS(DSHIFTL, double_shift_left)
  F77I_INTS(DSHIFTR, double_shift_right)
  F77I_INTS(POPCNT, bit_count, I4)
  F77I_INTS(POPPAR, bit_parity, I4)
  F77I_INTS(LEADZ, leading_zeros, I4)
  F77I_INTS(TRAILZ, trailing_zeros, I4)
  native<+left_mask<s::int32_t>>(IF::MASKL, INT, I4),
  native<+left_mask<s::int64_t>>(IF::MASKL, INT, I8),
  native<+left_mask<s::int16_t>>(IF::MASKL, INT, I2),
  native<+left_mask<s::int8_t>>(IF::MASKL, INT, I1),
  native<+right_mask<s::int32_t>>(IF::MASKR, INT, I4),
  native<+right_mask<s::int64_t>>(IF::MASKR, INT, I8),
  native<+right_mask<s::int16_t>>(IF::MASKR, INT, I2),
  native<+right_mask<s::int8_t>>(IF::MASKR, INT, I1),
  env_native<+floor_modulo>(IF::MODULO, INT),

  native<+[](float x, float y) { return s::fmax(y, x); }>(
      IF::MAX, R4, R4, Op::MAX_R4),
  native<+[](double x, double y) { return s::fmax(y, x); }>(
      IF::MAX, R8, R8, Op::MAX_R8),
  native<+[](float x, float y) { return s::fmin(y, x); }>(
      IF::MIN, R4, R4, Op::MIN_R4),
  native<+[](double x, double y) { return s::fmin(y, x); }>(
      IF::MIN, R8, R8, Op::MIN_R8),
  native<+[](float x) { return s::fabs(x); }>(IF::ABS, R4, R4, Op::ABS_R4),
  native<+[](double x) { return s::fabs(x); }>(IF::ABS, R8, R8, Op::ABS_R8),
  native<+[](float x) { return s::sqrt(x); }>(IF::SQRT, R4, R4, Op::SQRT_R4),
  native<+[](double x) { return s::sqrt(x); }>(IF::SQRT, R8, R8,
                                               Op::SQRT_R8),
  native<+[](double x, double y) { return x * y; }>(IF::DPROD, R8, R8,
                                                    Op::MUL_R8),

  F77I_REAL(AINT, s::trunc(x))
  F77I_REAL(ANINT, s::round(x))
  F77I_REAL(EXP, s::exp(x))
  F77I_REAL(LOG, s::log(x))
  F77I_REAL(LOG10, s::log10(x))
  F77I_REAL(SIN, s::sin(x))
  F77I_REAL(COS, s::cos(x))
  F77I_REAL(TAN, s::tan(x))
  F77I_REAL(ASIN, s::asin(x))
  F77I_REAL(ACOS, s::acos(x))
  F77I_REAL(ATAN, s::atan(x))
  F77I_REAL(SINH, s::sinh(x))
  F77I_REAL(COSH, s::cosh(x))
  F77I_REAL(TANH, s::tanh(x))
  F77I_REAL(ASINH, s::asinh(x))
  F77I_REAL(ACOSH, s::acosh(x))
  F77I_REAL(ATANH, s::atanh(x))
  F77I_REAL(SIND, sine_degrees(x))
  F77I_REAL(COSD, cosine_degrees(x))
  F77I_REAL(TAND, tangent_degrees(x))
  F77I_REAL(COTAND, -tangent_degrees(x + 90))
  F77I_REAL(COTAN, -s::tan(x + HALF_PI<decltype(x)>))
  F77I_REAL(ASIND, s::asin(x) * DEGREES<decltype(x)>)
  F77I_REAL(ACOSD, s::acos(x) * DEGREES<decltype(x)>)
  F77I_REAL(ATAND, s::atan(x) * DEGREES<decltype(x)>)
  F77I_REAL(GAMMA, s::tgamma(x))
  F77I_REAL(LOG_GAMMA, s::lgamma(x))
  F77I_REAL(ERF, s::erf(x))
  F77I_REAL(ERFC, s::erfc(x))
  // the C library has these for REAL*8 only
  F77I_REAL(BESSEL_J0, static_cast<decltype(x)>(::j0(x)))
  F77I_REAL(BESSEL_J1, static_cast<decltype(x)>(::j1(x)))
  F77I_REAL(BESSEL_Y0, static_cast<decltype(x)>(::y0(x)))
  F77I_REAL(BESSEL_Y1, static_cast<decltype(x)>(::y1(x)))
  F77I_REAL(FRACTION, fraction(x))
  F77I_REAL(SPACING, spacing(x))
  F77I_REAL(RRSPACING, relative_spacing(x))
  F77I_REAL2(ATAN2, s::atan2(x, y))
  F77I_REAL2(ATAN2D, s::atan2(x, y) * DEGREES<decltype(x)>)
  F77I_REAL2(HYPOT, s::hypot(x, y))
  F77I_REAL2(MOD, s::fmod(x, y))
  F77I_REAL2(MODULO, modulo(x, y))
  F77I_REAL2(SIGN, s::copysign(x, y))
  F77I_REAL2(DIM, positive_difference(x, y))
  native<+[](float x, double toward) {
    return s::nextafter(x, toward_sign<float>(toward));
  }>(IF::NEAREST, R4),
  native<+[](double x, double toward) {
    return s::nextafter(x, toward_sign<double>(toward));
  }>(IF::NEAREST, R8),
  native<+[](s::int32_t n, float x) {
    return static_cast<float>(::jn(n, static_cast<double>(x)));
  }>(IF::BESSEL_JN, INT, R4),
  native<+[](s::int32_t n, double x) { return ::jn(n, x); }>(
      IF::BESSEL_JN, INT, R8),
  native<+[](s::int32_t n, float x) {
    return static_cast<float>(::yn(n, static_cast<double>(x)));
  }>(IF::BESSEL_YN, INT, R4),
  native<+[](s::int32_t n, double x) { return ::yn(n, x); }>(
      IF::BESSEL_YN, INT, R8),
  native<+[](float x, s::int32_t n) { return s::scalbn(x, n); }>(
      IF::SCALE, R4),
  native<+[](double x, s::int32_t n) { return s::scalbn(x, n); }>(
      IF::SCALE, R8),
  native<+[](float x, s::int32_t n) { return s::scalbn(fraction(x), n); }>(
      IF::SET_EXPONENT, R4),
  native<+[](double x, s::int32_t n) { return s::scalbn(fraction(x), n); }>(
      IF::SET_EXPONENT, R8),
  native<+exponent_of<float>>(IF::EXPONENT, R4, I4),
  native<+exponent_of<double>>(IF::EXPONENT, R8, I4),
  native<+[](float x) { return s::isnan(x); }>(IF::ISNAN, R4, L4),
  native<+[](double x) { return s::isnan(x); }>(IF::ISNAN, R8, L4),
  F77I_REAL_TO_INT(FLOOR, (rounded_down<Int>(x)))
  F77I_REAL_TO_INT(CEILING, (rounded_up<Int>(x)))
  native<+[](float x) { return to_integer<s::int32_t>(s::round(x)); }>(
      IF::NINT, R4, I4),
  native<+[](float x) { return to_integer<s::int64_t>(s::round(x)); }>(
      IF::NINT, R4, I8),
  native<+[](double x) { return to_integer<s::int32_t>(s::round(x)); }>(
      IF::NINT, R8, I4),
  native<+[](double x) { return to_integer<s::int64_t>(s::round(x)); }>(
      IF::NINT, R8, I8),

  native<+[](float x, float y) { return Complex<float>{x, y}; }>(
      IF::COMPLEX, R4, C8),
  native<+[](Complex<float> z) { return z.im; }>(IF::AIMAG, C8, R4),
  native<+[](Complex<double> z) { return z.im; }>(IF::AIMAG, C16, R8),
  native<+[](Complex<float> z) { return Complex<float>{z.re, -z.im}; }>(
      IF::CONJG, C8),
  native<+[](Complex<double> z) { return Complex<double>{z.re, -z.im}; }>(
      IF::CONJG, C16),
  native<+[](Complex<float> z) -> float {
    return __builtin_cabsf(s::bit_cast<ComplexFloat>(z));
  }>(IF::ABS, C8, R4),
  native<+[](Complex<double> z) -> double {
    return __builtin_cabs(s::bit_cast<ComplexDouble>(z));
  }>(IF::ABS, C16, R8),
  F77I_COMPLEX(SQRT, csqrt)
  F77I_COMPLEX(EXP, cexp)
  F77I_COMPLEX(LOG, clog)
  F77I_COMPLEX(SIN, csin)
  F77I_COMPLEX(COS, ccos)
  F77I_COMPLEX(TAN, ctan)
  F77I_COMPLEX(ASIN, casin)
  F77I_COMPLEX(ACOS, cacos)
  F77I_COMPLEX(ATAN, catan)
  F77I_COMPLEX(SINH, csinh)
  F77I_COMPLEX(COSH, ccosh)
  F77I_COMPLEX(TANH, ctanh)
  F77I_COMPLEX(ASINH, casinh)
  F77I_COMPLEX(ACOSH, cacosh)
  F77I_COMPLEX(ATANH, catanh)
  native<+[](Complex<float> z) {
    auto x = s::bit_cast<ComplexFloat>(z);
    return s::bit_cast<Complex<float>>(ComplexFloat(__builtin_ccosf(x))) /
           s::bit_cast<Complex<float>>(ComplexFloat(__builtin_csinf(x)));
  }>(IF::COTAN, C8),
  native<+[](Complex<double> z) {
    auto x = s::bit_cast<ComplexDouble>(z);
    return s::bit_cast<Complex<double>>(ComplexDouble(__builtin_ccos(x))) /
           s::bit_cast<Complex<double>>(ComplexDouble(__builtin_csin(x)));
  }>(IF::COTAN, C16),

  native<+[](s::string_view text) {
    return static_cast<s::int64_t>(text.size());
  }>(IF::LEN, TEXT, I4),
  native<+[](s::string_view text) {
    return static_cast<s::int64_t>(without_blanks(text).size());
  }>(IF::LEN_TRIM, TEXT, I4),
  native<+[](s::string_view text) {
    return text.empty() ? 0 : static_cast<unsigned char>(text.front());
  }>(IF::ICHAR, TEXT, I4),
  native<+[](s::string_view text, s::string_view part, bool back) {
    return position(back ? text.rfind(part) : text.find(part));
  }>(IF::INDEX, TEXT, I4),
  native<+[](s::string_view text, s::string_view set, bool back) {
    return position(back ? text.find_last_of(set) : text.find_first_of(set));
  }>(IF::SCAN, TEXT, I4),
  native<+[](s::string_view text, s::string_view set, bool back) {
    return position(back ? text.find_last_not_of(set)
                         : text.find_first_not_of(set));
  }>(IF::VERIFY, TEXT, I4),
  native<+[](s::string_view a, s::string_view b) {
    return compare_text(a, b) >= 0;
  }>(IF::LGE, TEXT, L4),
  native<+[](s::string_view a, s::string_view b) {
    return compare_text(a, b) > 0;
  }>(IF::LGT, TEXT, L4),
  native<+[](s::string_view a, s::string_view b) {
    return compare_text(a, b) <= 0;
  }>(IF::LLE, TEXT, L4),
  native<+[](s::string_view a, s::string_view b) {
    return compare_text(a, b) < 0;
  }>(IF::LLT, TEXT, L4),
  native<+without_blanks>(IF::TRIM, TEXT, TEXT),
  native<+[](s::string_view) { return character('\n'); }>(
      IF::NEW_LINE, TEXT, TEXT),
  env_native<+[](NativeEnv& env, s::string_view text) {
    return adjusted(env, text, true);
  }>(IF::ADJUSTL, TEXT, TEXT),
  env_native<+[](NativeEnv& env, s::string_view text) {
    return adjusted(env, text, false);
  }>(IF::ADJUSTR, TEXT, TEXT),
  env_native<+repeated>(IF::REPEAT, TEXT, TEXT),

  env_native<+extreme_text<true>>(IF::MAX, TEXT, TEXT),
  env_native<+extreme_text<false>>(IF::MIN, TEXT, TEXT),
  env_native<+transfer_text>(IF::TRANSFER, INT, TEXT),
  env_native<+transfer_value>(IF::TRANSFER, TEXT, I8),
  native<+character_kind>(IF::SELECTED_CHAR_KIND, TEXT, I4),
  native<+logical_kind>(IF::SELECTED_LOGICAL_KIND, INT, I4),
  native<+[](double x, s::int64_t size, bool rounded) {
    return is_out_of_range(x, size, rounded);
  }>(IF::OUT_OF_RANGE, R8, L4),
  native<+[](s::int64_t x, s::int64_t size, bool rounded) {
    return is_out_of_range(x, size, rounded);
  }>(IF::OUT_OF_RANGE, INT, L4),

  F77I_REAL(ERFC_SCALED, scaled_erfc(x))
  F77I_HALF_TURNS(SINPI, sine_pi(x))
  F77I_HALF_TURNS(COSPI, cosine_pi(x))
  F77I_HALF_TURNS(TANPI, tangent_pi(x))
  F77I_HALF_TURNS(ASINPI, half_turns(s::asin(x)))
  F77I_HALF_TURNS(ACOSPI, half_turns(s::acos(x)))
  F77I_HALF_TURNS(ATANPI, half_turns(s::atan(x)))
  native<+[](float y, float x) {
    return static_cast<float>(half_turns(s::atan2(double{y}, double{x})));
  }>(IF::ATAN2PI, R4),
  native<+[](double y, double x) {
    return half_turns(s::atan2(y, x));
  }>(IF::ATAN2PI, R8),

  // values of one and of two slots
  native<+[](s::int64_t a, s::int64_t b, bool mask) { return mask ? a : b; }>(
      IF::MERGE, INT),
  native<+[](float a, float b, bool mask) { return mask ? a : b; }>(
      IF::MERGE, R4),
  native<+[](double a, double b, bool mask) { return mask ? a : b; }>(
      IF::MERGE, R8),
  native<+[](Complex<float> a, Complex<float> b, bool mask) {
    return mask ? a : b;
  }>(IF::MERGE, C8),
  native<+[](Complex<double> a, Complex<double> b, bool mask) {
    return mask ? a : b;
  }>(IF::MERGE, C16),
  native<+[](s::string_view a, s::string_view b, bool mask) {
    return mask ? a : b;
  }>(IF::MERGE, TEXT, TEXT),

  F77I_ARRAYS(SUM, array_sum)
  native<+array_sum<Complex<float>>>(IF::SUM, C8),
  native<+array_sum<Complex<double>>>(IF::SUM, C16),
  F77I_ARRAYS(PRODUCT, array_product)
  native<+array_product<Complex<float>>>(IF::PRODUCT, C8),
  native<+array_product<Complex<double>>>(IF::PRODUCT, C16),
  F77I_ARRAYS(MAXVAL, array_maximum)
  F77I_ARRAYS(MINVAL, array_minimum)
  F77I_LOGICALS(ALL, found == count)
  F77I_LOGICALS(ANY, found != 0)
  env_native<+array_extreme_text<true>>(IF::MAXVAL, TEXT, TEXT),
  env_native<+array_extreme_text<false>>(IF::MINVAL, TEXT, TEXT),
  F77I_LOGICALS(COUNT, found)
  F77I_LOGICALS(PARITY, found % 2 != 0)
  F77I_INTS(IALL, array_and)
  F77I_INTS(IANY, array_or)
  F77I_INTS(IPARITY, array_xor)
  native<+euclidean_norm<float>>(IF::NORM2, R4),
  native<+euclidean_norm<double>>(IF::NORM2, R8),
  F77I_LOCATIONS(MAXLOC, true)
  F77I_LOCATIONS(MINLOC, false)
  native<+true_position>(IF::FINDLOC, FunType(TY::LOGICAL, 1), I8),
  env_native<+check_dimension>(IF::DIMENSION, I8),
  env_native<+dot_product<s::int8_t>>(IF::DOT_PRODUCT, I1),
  env_native<+dot_product<s::int16_t>>(IF::DOT_PRODUCT, I2),
  env_native<+dot_product<s::int32_t>>(IF::DOT_PRODUCT, I4),
  env_native<+dot_product<s::int64_t>>(IF::DOT_PRODUCT, I8),
  env_native<+dot_product<float>>(IF::DOT_PRODUCT, R4),
  env_native<+dot_product<double>>(IF::DOT_PRODUCT, R8),
  env_native<+dot_product_complex<float>>(IF::DOT_PRODUCT, C8),
  env_native<+dot_product_complex<double>>(IF::DOT_PRODUCT, C16),
  env_native<+dot_product_logical>(IF::DOT_PRODUCT, L4, L4),

  // the slots of a Ref
  native<+[](s::int64_t address, s::int64_t) { return address; }>(
      IF::LOC, NONE, I8),
  env_native<+[](NativeEnv& env, s::int64_t a, s::int64_t b) {
    return store_times(env, used_times(), a, b);
  }>(IF::ELAPSED, NONE, R4),
  env_native<+time_since_last>(IF::DTIME, NONE, R4),
  env_native<+random_integer>(IF::IRAND, I4, I4),
  env_native<+random_real>(IF::RAND, I4, R4),
  env_native<+[](NativeEnv& env, s::int32_t start) {
    env.random = start == 0 ? NativeEnv::RANDOM_START
                            : static_cast<s::uint64_t>(s::int64_t{start});
  }>(IF::SRAND, I4, NONE),
  native<+used_time<float>>(IF::CPU_TIME, NONE, R4),
  native<+used_time<double>>(IF::CPU_TIME, NONE, R8),
  native<+[] { return static_cast<s::int32_t>(s::time(nullptr)); }>(
      IF::TIME, NONE, I4),
  native<+[] { return static_cast<s::int64_t>(s::time(nullptr)); }>(
      IF::TIME, NONE, I8),
  native<+[] { return static_cast<s::int32_t>(s::clock()); }>(
      IF::MCLOCK, NONE, I4),
  native<+[] { return static_cast<s::int64_t>(s::clock()); }>(
      IF::MCLOCK, NONE, I8),
  native<+system_clock<s::int32_t, 1000>>(IF::SYSTEM_CLOCK, INT, I4),
  native<+system_clock<s::int64_t, 1'000'000'000>>(IF::SYSTEM_CLOCK, INT, I8),

  // the state of the program: only the result tells natives of one name
  // apart
  env_native<+check_access>(IF::ACCESS, NONE, I4),
  env_native<+set_alarm>(IF::ALARM, NONE, I4),
  env_native<+argument_count>(IF::ARGUMENT_COUNT, NONE, I4),
  env_native<+print_calls>(IF::BACKTRACE, NONE, NONE),
  env_native<+change_directory>(IF::CHDIR, NONE, I4),
  env_native<+change_mode>(IF::CHMOD, NONE, I4),
  env_native<+time_text>(IF::CTIME, NONE, TEXT),
  env_native<+store_time_text>(IF::CTIME, NONE, NONE),
  env_native<+store_date_and_time>(IF::DATE_AND_TIME, NONE, NONE),
  env_native<+execute_command>(IF::EXECUTE_COMMAND_LINE, NONE, NONE),
  env_native<+date_text>(IF::FDATE, NONE, TEXT),
  env_native<+store_date_text>(IF::FDATE, NONE, NONE),
  env_native<+[](NativeEnv& env, Target c) {
    return get_character(env, 5, c);
  }>(IF::FGET, NONE, I4),
  env_native<+get_character>(IF::FGETC, NONE, I4),
  env_native<+unit_descriptor>(IF::FNUM, NONE, I4),
  env_native<+[](NativeEnv& env, s::string_view c) {
    return put_character(env, 6, c);
  }>(IF::FPUT, NONE, I4),
  env_native<+put_character>(IF::FPUTC, NONE, I4),
  env_native<+free_memory>(IF::FREE, NONE, NONE),
  env_native<+move_unit>(IF::FSEEK, NONE, I4),
  env_native<+unit_status>(IF::FSTAT, NONE, I4),
  env_native<+unit_offset>(IF::FTELL, NONE, I8),
  env_native<+get_error_text>(IF::GERROR, NONE, NONE),
  env_native<+get_argument>(IF::GETARG, NONE, NONE),
  env_native<+get_directory>(IF::GETCWD, NONE, I4),
  env_native<+get_environment>(IF::GETENV, NONE, NONE),
  native<+[] { return static_cast<s::int64_t>(::getgid()); }>(
      IF::GETGID, NONE, I4),
  env_native<+login_name>(IF::GETLOG, NONE, NONE),
  native<+[] { return static_cast<s::int64_t>(::getpid()); }>(
      IF::GETPID, NONE, I4),
  native<+[] { return static_cast<s::int64_t>(::getuid()); }>(
      IF::GETUID, NONE, I4),
  env_native<+get_command>(IF::GET_COMMAND, NONE, NONE),
  env_native<+get_command_argument>(IF::GET_COMMAND_ARGUMENT, NONE, NONE),
  env_native<+get_environment_variable>(IF::GET_ENVIRONMENT_VARIABLE, NONE,
                                        NONE),
  env_native<+store_utc>(IF::GMTIME, NONE, NONE),
  env_native<+host_name>(IF::HOSTNM, NONE, I4),
  env_native<+store_date>(IF::IDATE, NONE, NONE),
  env_native<+last_error>(IF::IERRNO, NONE, I4),
  env_native<+is_terminal>(IF::ISATTY, NONE, L4),
  env_native<+store_time>(IF::ITIME, NONE, NONE),
  env_native<+send_signal>(IF::KILL, NONE, I4),
  env_native<+link_file>(IF::LINK, NONE, I4),
  env_native<+link_status>(IF::LSTAT, NONE, I4),
  env_native<+store_local>(IF::LTIME, NONE, NONE),
  env_native<+allocate_memory>(IF::MALLOC, NONE, I8),
  env_native<+print_error>(IF::PERROR, NONE, NONE),
  env_native<+initialize_random>(IF::RANDOM_INIT, NONE, NONE),
  env_native<+fill_random>(IF::RANDOM_NUMBER, NONE, NONE),
  env_native<+seed_random>(IF::RANDOM_SEED, NONE, NONE),
  env_native<+rename_file>(IF::RENAME, NONE, I4),
  env_native<+seconds_since>(IF::SECNDS, NONE, R4),
  env_native<+set_signal>(IF::SIGNAL, NONE, I4),
  native<+wait_seconds>(IF::SLEEP, NONE, NONE),
  env_native<+next_separator>(IF::SPLIT, NONE, NONE),
  env_native<+file_status>(IF::STAT, NONE, I4),
  env_native<+link_symbolic>(IF::SYMLNK, NONE, I4),
  env_native<+run_command>(IF::SYSTEM, NONE, I4),
  env_native<+terminal_name>(IF::TTYNAM, NONE, TEXT),
  env_native<+get_terminal_name>(IF::TTYNAM, NONE, NONE),
  native<+set_file_mask>(IF::UMASK, NONE, I4),
  env_native<+unlink_file>(IF::UNLINK, NONE, I4),
  env_native<+remainder>(IF::MOD, INT, INT, Op::MOD_I),
  F77I_INTS(DIFFERENCE, exact_difference)
};

constexpr s::size_t COUNT = s::size(NATIVES);
constexpr s::size_t FUNCTIONS = static_cast<s::size_t>(IF::TRANSFER) + 1;

// The natives of each function: the first, and to each the next.
struct Chains {
  s::array<s::uint32_t, FUNCTIONS> first;
  s::array<s::uint32_t, COUNT> next;
};

constexpr Chains CHAINS = [] {
  Chains chains{};
  chains.first.fill(COUNT);
  for (s::uint32_t i = COUNT; i-- > 0;) {
    auto f = static_cast<s::size_t>(NATIVES[i].function);
    chains.next[i] = chains.first[f];
    chains.first[f] = i;
  }
  return chains;
}();

// The other names of the functions, blank separated.
struct Names {
  IF function;
  s::string_view names;
};

constexpr Names NAMES[] = {
  {IF::ABS, "IABS DABS CABS CDABS ZABS"},
  {IF::ACOS, "DACOS"}, {IF::ACOSD, "DACOSD"}, {IF::ACOSH, "DACOSH"},
  {IF::ARGUMENT_COUNT, "IARGC COMMAND_ARGUMENT_COUNT"},
  {IF::AIMAG, "DIMAG IMAG IMAGPART"}, {IF::AINT, "DINT"},
  {IF::ANINT, "DNINT"}, {IF::ASIN, "DASIN"}, {IF::ASIND, "DASIND"},
  {IF::ASINH, "DASINH"}, {IF::ATAN, "DATAN"}, {IF::ATAN2, "DATAN2"},
  {IF::ATAN2D, "DATAN2D"}, {IF::ATAND, "DATAND"}, {IF::ATANH, "DATANH"},
  {IF::BESSEL_J0, "BESJ0 DBESJ0"}, {IF::BESSEL_J1, "BESJ1 DBESJ1"},
  {IF::BESSEL_JN, "BESJN DBESJN"}, {IF::BESSEL_Y0, "BESY0 DBESY0"},
  {IF::BESSEL_Y1, "BESY1 DBESY1"}, {IF::BESSEL_YN, "BESYN DBESYN"},
  {IF::CHAR, "ACHAR"}, {IF::COMPLEX, "CMPLX DCMPLX"}, {IF::CONJG, "DCONJG"},
  {IF::CONVERT, "INT IFIX IDINT REAL FLOAT SNGL DBLE DREAL DFLOAT INT2 INT8 "
                "LOGICAL REALPART"},
  {IF::COS, "DCOS CCOS CDCOS ZCOS"}, {IF::COSD, "DCOSD"},
  {IF::COSH, "DCOSH"}, {IF::COTAN, "DCOTAN CCOTAN ZCOTAN"},
  {IF::COTAND, "DCOTAND"}, {IF::CPU_TIME, "SECOND"}, {IF::DIM, "IDIM DDIM"},
  {IF::ELAPSED, "ETIME"}, {IF::ERF, "DERF"}, {IF::ERFC, "DERFC"},
  {IF::EXP, "DEXP CEXP CDEXP ZEXP"},
  {IF::GAMMA, "DGAMMA"}, {IF::IAND, "AND"}, {IF::ICHAR, "IACHAR"},
  {IF::IEOR, "XOR"}, {IF::IOR, "OR"},
  {IF::INQUIRY, "BIT_SIZE DIGITS EPSILON HUGE KIND MAXEXPONENT MINEXPONENT "
                "PRECISION RADIX RANGE RANK STORAGE_SIZE TINY"},
  {IF::LEN_TRIM, "LNBLNK"}, {IF::LOG, "ALOG DLOG CLOG CDLOG ZLOG"},
  {IF::LOG10, "ALOG10 DLOG10"}, {IF::LOG_GAMMA, "LGAMMA ALGAMA DLGAMA"},
  {IF::MAX, "MAX0 MAX1 AMAX0 AMAX1 DMAX1"}, {IF::MCLOCK, "MCLOCK8"},
  {IF::MIN, "MIN0 MIN1 AMIN0 AMIN1 DMIN1"}, {IF::MOD, "AMOD DMOD"},
  {IF::NINT, "IDNINT"}, {IF::RAND, "RAN"}, {IF::RSHIFT, "SHIFTA"},
  {IF::SHIFTL, "LSHIFT"}, {IF::SIGN, "ISIGN DSIGN"},
  {IF::SIN, "DSIN CSIN CDSIN ZSIN"}, {IF::SIND, "DSIND"},
  {IF::SINH, "DSINH"}, {IF::SQRT, "DSQRT CSQRT CDSQRT ZSQRT"},
  {IF::TAN, "DTAN"}, {IF::TAND, "DTAND"}, {IF::TANH, "DTANH"},
  {IF::TIME, "TIME8"},
};

constexpr s::string_view FUNCTION_NAMES[] = {
#define F77I_FUNCTION(name) #name,
  F77I_FUNCTIONS
#undef F77I_FUNCTION
};

} // namespace

s::string_view function_name(IF f) {
  return FUNCTION_NAMES[static_cast<s::size_t>(f)];
}

s::optional<IF> intrinsic_function(s::string_view name) {
  static const umap<s::string_view, IF> table = [] {
    umap<s::string_view, IF> all;
    for (s::size_t i = 0; i < FUNCTIONS; ++i)
      all.emplace(FUNCTION_NAMES[i], static_cast<IF>(i));
    // names of the implementation, not of functions
    for (s::string_view own : {"ARGUMENT_COUNT", "CONVERT", "INQUIRY",
                               "DIFFERENCE", "ELAPSED", "DIMENSION",
                               "ROTATE"})
      all.erase(own);
    for (const Names& entry : NAMES)
      for (s::string_view rest = entry.names; not rest.empty();) {
        s::size_t end = s::min(rest.find(' '), rest.size());
        all.emplace(rest.substr(0, end), entry.function);
        rest.remove_prefix(s::min(end + 1, rest.size()));
      }
    return all;
  }();
  auto it = table.find(name);
  return it == table.end() ? s::nullopt : s::optional(it->second);
}

s::span<const Native> natives() { return NATIVES; }

s::optional<s::uint32_t> find_native(IF f, FunType type, FunType result) {
  // LOGICAL values are 0 and 1
  auto fits = [](FunType wanted, FunType given) {
    return wanted.type == given.type and
           (wanted.size == 0 or wanted.size == given.size);
  };
  s::optional<s::uint32_t> first;
  for (s::uint32_t i = CHAINS.first[static_cast<s::size_t>(f)]; i < COUNT;
       i = CHAINS.next[i]) {
    if (not fits(NATIVES[i].type, type)) continue;
    if (fits(NATIVES[i].result, result)) return i;
    if (not first) first = i;
  }
  if (not first and type.type == TY::LOGICAL)
    return find_native(f, FunType(TY::INTEGER, type.size), result);
  return first;
}

s::string native_name(const Native& native) {
  s::string name(function_name(native.function));
  if (native.function == IF::ELAPSED) name = "ETIME";
  if (native.type.type == TY::VOID) return name;
  if (native.type.type == TY::CHARACTER or native.type.size == 0)
    return name + " " + type_keyword(native.type.type);
  return name + " " + type_text(native.type);
}

} // namespace f77i
