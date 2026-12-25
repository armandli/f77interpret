#include <list_output.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <algorithm>
#include <charconv>

namespace f77i {

namespace {

// value with digits significant digits as F when 0.1 <= |value| <
// 10**digits or value is 0, with exponent_blanks blanks after it, else as E
// with one digit before the point and exponent_digits in the exponent; an E
// form in a COMPLEX value has one digit more.
s::string real_text(
    double value,
    int digits,
    int exponent_digits,
    bool complex)
{
  if (s::isnan(value)) return "NaN";
  if (s::isinf(value)) {
    s::string text = complex ? "Inf" : "Infinity";
    return s::signbit(value) ? "-" + text : text;
  }
  // d.ddd...e+ddd
  char buffer[40];
  int length = s::snprintf(buffer, sizeof buffer, "%.*e", digits - 1,
                           s::fabs(value));
  s::string_view text(buffer, static_cast<s::size_t>(length));
  s::size_t e = text.find('e');
  int exponent = s::atoi(buffer + e + 1);
  s::string out = s::signbit(value) ? "-" : "";
  if (value != 0 and (exponent < -1 or exponent >= digits)) {
    if (complex) {
      length = s::snprintf(buffer, sizeof buffer, "%.*e", digits,
                           s::fabs(value));
      text = s::string_view(buffer, static_cast<s::size_t>(length));
      e = text.find('e');
      exponent = s::atoi(buffer + e + 1);
    }
    out += text.substr(0, e);
    s::string power = s::to_string(s::abs(exponent));
    out += exponent < 0 ? "E-" : "E+";
    out.append(static_cast<s::size_t>(exponent_digits) - power.size(), '0');
    return out + power;
  }
  s::string mantissa(1, text.front());
  mantissa += text.substr(2, e - 2);
  if (exponent < 0) {
    out += "0." + mantissa;
  } else {
    auto point = static_cast<s::size_t>(exponent) + 1;
    out += mantissa.substr(0, point) + "." + mantissa.substr(point);
  }
  if (not complex)
    out.append(static_cast<s::size_t>(exponent_digits) + 2, ' ');
  return out;
}

template <typename Real>
s::string complex_text(Complex<Real> value) {
  constexpr bool SINGLE = sizeof(Real) == 4;
  auto part = [](Real v) {
    return real_text(static_cast<double>(v), SINGLE ? 9 : 17, SINGLE ? 2 : 3,
                     true);
  };
  return "(" + part(value.re) + "," + part(value.im) + ")";
}

} // namespace

// The item right-justified in width columns after the blank that separates
// it from the one before. The blank stays when the item does not fit.
void ListOutput::item(s::string_view value, s::size_t width) {
  width = s::max(width, value.size());
  char* to = take(1, width);
  if (to == nullptr) return;
  *to = ' ';
  to = take(width);
  if (to == nullptr) return;
  s::size_t blanks = width - value.size();
  s::memset(to, ' ', blanks);
  s::memcpy(to + blanks, value.data(), value.size());
  mAfterText = false;
}

void ListOutput::integer(s::int64_t value, s::size_t size) {
  char digits[24];
  auto end = s::to_chars(digits, digits + sizeof digits, value).ptr;
  s::size_t width = size == 1 ? 4 : size == 2 ? 6 : size == 4 ? 11 : 20;
  item(s::string_view(digits, static_cast<s::size_t>(end - digits)), width);
}

void ListOutput::real(float value) {
  item(real_text(static_cast<double>(value), 9, 2, false), 16);
}

void ListOutput::real(double value) {
  item(real_text(value, 17, 3, false), 25);
}

void ListOutput::complex(Complex<float> value) {
  item(complex_text(value), 35);
}

void ListOutput::complex(Complex<double> value) {
  item(complex_text(value), 53);
}

void ListOutput::text(s::string_view value) {
  if (not mAfterText) {
    char* blank = take(1, value.size());
    if (blank == nullptr) return;
    *blank = ' ';
  }
  char* to = take(value.size());
  // the value may be a part of the internal file
  if (to != nullptr) s::memmove(to, value.data(), value.size());
  mAfterText = true;
}

} // namespace f77i
