#include <real_text.h>

#include <cmath>
#include <cstring>

#include <algorithm>
#include <charconv>
#include <string_view>

namespace f77i {

namespace {

// significant digits that no REAL*8 needs more of
constexpr s::int64_t MAX_SIGNIFICANT = 800;

// The digits before the point, one to three, that leave an exponent which is
// a multiple of 3, for a value of point digits before its point.
s::int64_t thousands(s::int64_t point) {
  return ((point - 1) % 3 + 3) % 3 + 1;
}

// The digits before the point with which Gw.d writes a value as F, -1 if it
// writes it as E. As in libgfortran, the limits are computed in the kind of
// the value, so one next to a limit may fall on the other side of it.
template <typename T>
s::int64_t general_whole(T value, s::int64_t digits) {
  if (value == 0) return 1;
  T power = 1;
  for (s::int64_t i = 0; i < digits and s::isfinite(power); ++i)
    power *= 10;
  T part = 1 - T(0.5) / power;
  if (value < static_cast<T>(0.1 * static_cast<double>(part)) or
      power - value <= T(0.5))
    return -1;
  s::int64_t whole = 0;
  for (T limit = 1; whole < digits and value >= limit * part; ++whole)
    limit *= 10;
  return whole;
}

} // namespace

RealText::RealText(double value, const RealEdit& edit) {
  if (s::signbit(value)) mSign = '-';
  else if (edit.plus) mSign = '+';
  if (not s::isfinite(value)) {
    special(value, edit);
    return;
  }
  value = s::fabs(value);
  if (edit.kind == FD::F) {
    round_fixed(value, s::int64_t{edit.digits} + edit.scale, edit.scale);
    fixed(edit.digits);
  } else if (edit.kind == FD::G) {
    general(value, edit);
  } else {
    exponential(value, edit);
  }
  fit(edit);
}

// ------------------------------------------------------------------
// digits
// ------------------------------------------------------------------

void RealText::round_fixed(
    double value,
    s::int64_t decimals,
    s::int32_t scale)
{
  if (decimals < 0) return round_left(value, -decimals, scale);
  int shown = static_cast<int>(s::min<s::int64_t>(decimals, MAX_FRACTION));
  char* last = s::to_chars(mDigits, mDigits + MAX_DIGITS, value,
                           s::chars_format::fixed, shown).ptr;
  s::ptrdiff_t whole = last - mDigits - (shown == 0 ? 0 : shown + 1);
  s::ptrdiff_t zeros = 0;       // before the first other digit
  if (mDigits[0] == '0') {
    zeros = shown == 0 ? 1 : 2;
    while (mDigits + zeros < last and mDigits[zeros] == '0')
      ++zeros;
    mPoint = 2 - zeros;
    s::memmove(mDigits, mDigits + zeros,
               static_cast<s::size_t>(last - mDigits - zeros));
  } else {
    mPoint = whole;
    if (shown != 0)
      s::memmove(mDigits + whole, mDigits + whole + 1,
                 static_cast<s::size_t>(shown));
    zeros = shown == 0 ? 0 : 1;
  }
  mCount = static_cast<int>(last - mDigits - zeros);
  mPoint = mCount == 0 ? 0 : mPoint + scale;
}

void RealText::round_digits(double value, s::int64_t count) {
  auto shown = static_cast<int>(s::min(count, MAX_SIGNIFICANT));
  char* last = s::to_chars(mDigits, mDigits + MAX_DIGITS, value,
                           s::chars_format::scientific, shown - 1).ptr;
  if (value == 0) {
    mCount = 0;
    mPoint = 0;
    return;
  }
  // d.ddde+xx
  char* e = mDigits + shown + (shown == 1 ? 0 : 1);
  int exponent = 0;
  s::from_chars(e + 2, last, exponent);
  mPoint = (e[1] == '-' ? -exponent : exponent) + 1;
  s::memmove(mDigits + 1, mDigits + 2, static_cast<s::size_t>(shown - 1));
  mCount = shown;
}

void RealText::round_left(
    double value,
    s::int64_t place,
    s::int32_t scale)
{
  round_digits(value, MAX_SIGNIFICANT);
  s::int64_t kept = mPoint - place;
  bool up = false;
  if (kept >= 0 and kept < mCount) {
    char next = mDigits[kept];
    bool tie = next == '5' and
               s::all_of(mDigits + kept + 1, mDigits + mCount,
                         [](char c) { return c == '0'; });
    bool odd = kept > 0 and (mDigits[kept - 1] - '0') % 2 != 0;
    up = tie ? odd : next >= '5';
  }
  s::int64_t at = s::clamp<s::int64_t>(kept, 0, mCount);
  while (up and at > 0 and mDigits[at - 1] == '9')
    --at;
  if (up and at > 0) {
    ++mDigits[at - 1];
  } else if (up) {
    mDigits[0] = '1';
    at = 1;
    ++mPoint;
  }
  mCount = static_cast<int>(at);
  mPoint = mCount == 0 ? 0 : mPoint + scale;
}

// ------------------------------------------------------------------
// fields
// ------------------------------------------------------------------

void RealText::special(double value, const RealEdit& edit) {
  bool nan = s::isnan(value);
  if (nan) mSign = '\0';
  bool sign = mSign != '\0';
  mWidth = edit.width != 0 ? edit.width : sign ? 4 : 3;
  mNumber = false;
  mFits = mWidth >= (mSign == '-' ? 4 : 3);
  if (mWidth == 3) mSign = '\0';
  sign = mSign != '\0';
  s::string_view text = nan ? "NaN"
                        : mWidth > (sign ? 8 : 7) ? "Infinity" : "Inf";
  s::memcpy(mDigits, text.data(), text.size());
  mCount = static_cast<int>(text.size());
  mBlanks = mWidth - mCount - (sign ? 1 : 0);
}

// The digits before the point and decimals after it.
void RealText::fixed(s::int64_t decimals) {
  mWhole = s::max<s::int64_t>(mPoint, 0);
  mSkip = mPoint;
  mFraction = decimals;
}

// Gw.d writes a value that has its point within d digits once rounded to
// them as F, with blanks in the place of the exponent, else as E.
void RealText::general(double value, RealEdit edit) {
  bool full = edit.width == 0 and edit.digits <= 0;
  if (full) edit.digits = edit.size == 8 ? 17 : 9;
  if (edit.digits == 0) return exponential(value, edit);
  s::int64_t whole = edit.size == 8
      ? general_whole(value, edit.digits)
      : general_whole(static_cast<float>(value), edit.digits);
  if (whole < 0) {
    // the scale factor adds no digit to all of them
    if (full and edit.scale > 0) --edit.digits;
    return exponential(value, edit);
  }
  round_fixed(value, edit.digits - whole, 0);
  fixed(edit.digits - whole);
  if (edit.width != 0) mTail = edit.exponent <= 0 ? 4 : edit.exponent + 2;
}

// E and D have the scale factor's digits before the point, ES one, EN one
// to three.
void RealText::exponential(double value, const RealEdit& edit) {
  bool shifts = edit.kind != FD::ES and edit.kind != FD::EN;
  s::int64_t digits = edit.digits;
  s::int64_t whole = edit.scale;
  mValid = not shifts or (whole > -digits and whole < digits + 2);
  if (not mValid) return;
  if (edit.kind == FD::ES) {
    whole = 1;
  } else if (edit.kind == FD::EN) {
    // enough digits to tell a value from the power of ten above it
    round_digits(value, 40);
    whole = thousands(mPoint);
  }
  round_digits(value, not shifts ? whole + digits
                      : whole > 0 ? digits + 1 : digits + whole);
  // rounding makes 1.0E+03 of 999.95
  if (edit.kind == FD::EN) whole = value == 0 ? 1 : thousands(mPoint);
  mWhole = s::max<s::int64_t>(whole, 0);
  mSkip = whole;
  mFraction = shifts and whole > 0 ? digits - whole + 1 : digits;
  set_exponent(value == 0 ? 0 : mPoint - whole, edit);
}

// E+dd; +ddd without a letter if that takes three digits, which a field
// without a width has room for. G0 leaves an exponent of 0 out.
void RealText::set_exponent(s::int64_t value, const RealEdit& edit) {
  if (value == 0 and edit.kind == FD::G and edit.width == 0) return;
  s::int64_t size = value < 0 ? -value : value;
  int digits = 1;
  for (s::int64_t left = size; left >= 10; left /= 10)
    ++digits;
  mPower = value;
  mLetter = edit.kind == FD::D ? 'D' : 'E';
  if (edit.exponent > 0) {
    mPowerDigits = edit.exponent;
  } else if (edit.exponent == 0) {
    mPowerDigits = digits;
  } else if (edit.width == 0) {
    mPowerDigits = s::max(digits, edit.size == 8 ? 3 : 2);
  } else if (digits <= 2) {
    mPowerDigits = 2;
  } else {
    mPowerDigits = 3;
    mLetter = '\0';
  }
  mFits = digits <= mPowerDigits;
}

// Decides on the blanks before the number, the zero before its point, and
// whether it has room.
void RealText::fit(const RealEdit& edit) {
  s::int64_t size = mWhole + 1 + mFraction + mTail;
  if (mSign != '\0') ++size;
  if (not mFits) --size;
  else if (mPowerDigits != 0) size += mPowerDigits + (mLetter != '\0' ? 2 : 1);
  if (edit.width == 0) {
    // libgfortran has a zero there if the number then fits in the width of a
    // list-directed item
    mZero = mWhole == 0 and
            (edit.kind == FD::F ? mFraction == 0
                                : size < (edit.size == 8 ? 25 : 16));
    mWidth = size + (mZero ? 1 : 0);
    return;
  }
  mWidth = edit.width;
  mBlanks = mWidth - size;
  s::int64_t field = mWidth - mTail;
  if (mBlanks < 0 or field == 1 or (field == 2 and mSign != '\0'))
    mFits = false;
  mZero = mWhole == 0 and mBlanks > 0;
  if (mZero) --mBlanks;
}

// count digits from the one at index from on; those before the first and
// after the last are zeros.
char* RealText::put_digits(
    char* to,
    s::int64_t from,
    s::int64_t count) const
{
  s::int64_t zeros = s::clamp<s::int64_t>(-from, 0, count);
  s::memset(to, '0', static_cast<s::size_t>(zeros));
  from += zeros;
  s::int64_t shown = s::clamp<s::int64_t>(mCount - from, 0, count - zeros);
  if (shown != 0)
    s::memcpy(to + zeros, mDigits + from, static_cast<s::size_t>(shown));
  s::int64_t left = count - zeros - shown;
  s::memset(to + zeros + shown, '0', static_cast<s::size_t>(left));
  return to + count;
}

void RealText::put(char* to) const {
  if (not mFits) {
    s::memset(to, '*', size());
    return;
  }
  s::memset(to, ' ', static_cast<s::size_t>(mBlanks));
  to += mBlanks;
  if (mSign != '\0') *to++ = mSign;
  if (not mNumber) {
    s::memcpy(to, mDigits, static_cast<s::size_t>(mCount));
    return;
  }
  if (mZero) *to++ = '0';
  to = put_digits(to, 0, mWhole);
  *to++ = '.';
  to = put_digits(to, mSkip, mFraction);
  if (mPowerDigits != 0) {
    if (mLetter != '\0') *to++ = mLetter;
    *to++ = mPower < 0 ? '-' : '+';
    char* last = to + mPowerDigits;
    s::int64_t left = mPower < 0 ? -mPower : mPower;
    char* first = last;
    for (; left != 0; left /= 10)
      *--first = static_cast<char>('0' + left % 10);
    s::memset(to, '0', static_cast<s::size_t>(first - to));
    to = last;
  }
  s::memset(to, ' ', static_cast<s::size_t>(mTail));
}

} // namespace f77i
