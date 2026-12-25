#ifndef F77INTERPRET_INTERP_REAL_TEXT_H
#define F77INTERPRET_INTERP_REAL_TEXT_H

#include <cstddef>
#include <cstdint>

#include <alias.h>
#include <format.h>

namespace f77i {

// How an edit descriptor writes a REAL value: its kind (F, E, EN, ES, D, G)
// and numbers as in FormatItem.
struct RealEdit {
  s::int32_t width;     // 0: as many characters as needed
  s::int32_t digits;    // for G0 at most 0: as the value's kind needs
  s::int32_t exponent;  // digits of it, 0: as many as needed, -1: absent
  s::int32_t scale;     // k of kP
  FD kind;
  bool plus;            // a sign before a positive value (SP)
  s::uint8_t size;      // bytes of the value's kind, 4 or 8
};

// The decimal digits of a value and their places in a field, as gfortran
// writes them: first the constructor finds the size, then put() writes. All
// values are rounded correctly, ties to an even digit.
struct RealText {
  RealText(double value, const RealEdit& edit);

  // Whether the scale factor suits the digits of an E, D or G field:
  // -d < k < d + 2. Else there is nothing to put.
  bool is_valid() const { return mValid; }
  s::size_t size() const { return static_cast<s::size_t>(mWidth); }
  void put(char* to) const;

private:
  // Enough for any REAL*8: 309 digits before the point, 1074 after it; past
  // the last digit are zeros.
  static constexpr int MAX_FRACTION = 1074;
  static constexpr int MAX_DIGITS = 309 + MAX_FRACTION + 1;

  // the digits rounded to decimals after the point, the point shifted by
  // the scale factor to the right
  void round_fixed(double value, s::int64_t decimals, s::int32_t scale);
  // the digits rounded to count significant ones
  void round_digits(double value, s::int64_t count);
  // the digits as they are, rounded from the 10**place on
  void round_left(double value, s::int64_t place, s::int32_t scale);
  void special(double value, const RealEdit& edit);
  void fixed(s::int64_t decimals);
  void general(double value, RealEdit edit);
  void exponential(double value, const RealEdit& edit);
  void set_exponent(s::int64_t value, const RealEdit& edit);
  void fit(const RealEdit& edit);
  char* put_digits(char* to, s::int64_t from, s::int64_t count) const;

  s::int64_t mWidth = 0;        // of the field
  s::int64_t mWhole = 0;        // digits before the point, from the first on
  s::int64_t mFraction = 0;     // digits after it
  s::int64_t mSkip = 0;         // the first of these, zeros if negative
  s::int64_t mBlanks = 0;       // before the number
  s::int64_t mTail = 0;         // blanks after it
  // the value is 0.d1d2d3... times 10**mPoint; no digits: zero
  s::int64_t mPoint = 0;
  s::int64_t mPower = 0;        // the exponent
  s::int64_t mPowerDigits = 0;  // at least so many; 0: no exponent
  int mCount = 0;               // of digits
  char mSign = '\0';            // '\0': none
  char mLetter = '\0';          // of the exponent, '\0': none
  bool mZero = false;           // a zero before the point
  bool mFits = true;            // else asterisks
  bool mValid = true;
  bool mNumber = true;          // else mDigits is the text
  char mDigits[MAX_DIGITS];
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_REAL_TEXT_H
