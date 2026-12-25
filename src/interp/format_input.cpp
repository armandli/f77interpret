#include <format_input.h>

#include <cstdlib>
#include <cstring>

#include <algorithm>

#include <arith.h>

namespace f77i {

namespace {

// as much of a wrong field as a message shows
constexpr s::size_t MAX_SHOWN = 40;
// The largest exponent libgfortran takes, after the decimals and the scale
// factor.
constexpr int MAX_EXPONENT = 9999;

char upper(char c) {
  return c >= 'a' and c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
}

bool is_letter_or_digit(char c) {
  return (c >= '0' and c <= '9') or (upper(c) >= 'A' and upper(c) <= 'Z');
}

s::string_view skip_blanks(s::string_view text) {
  text.remove_prefix(s::min(text.find_first_not_of(' '), text.size()));
  return text;
}

// Whether text starts with word, which is in upper case.
bool starts_with_word(s::string_view text, s::string_view word) {
  return text.size() >= word.size() and
         s::equal(word.begin(), word.end(), text.begin(),
                  [](char a, char b) { return a == upper(b); });
}

// the value of a digit in any base; one out of range for another character
int digit_value(char c) {
  if (c >= '0' and c <= '9') return c - '0';
  c = upper(c);
  return c >= 'A' and c <= 'F' ? c - 'A' + 10 : 99;
}

s::string_view type_name(TY type) {
  switch (type) {
  case TY::INTEGER:   return "an INTEGER";
  case TY::LOGICAL:   return "a LOGICAL";
  case TY::CHARACTER: return "a CHARACTER";
  default:            return "a REAL";
  }
}

} // namespace

void FormatInput::begin(
    RecordReader& in,
    const FormatCode& code,
    bool zeros)
{
  start(in);
  mScale = 0;
  mZeros = zeros;
  start_format(code);
}

// ------------------------------------------------------------------
// the format
// ------------------------------------------------------------------

void FormatInput::control(const FormatItem& item) {
  s::size_t at = mIn->position();
  auto distance = static_cast<s::size_t>(s::max(item.width, 0));
  switch (item.kind) {
  case FD::X: case FD::TR:
    mIn->move_to(at + distance);

  break; case FD::TL:
    mIn->move_to(at - s::min(at, distance));

  break; case FD::T:
    mIn->move_to(distance - 1);

  break; case FD::SLASH:
    next_record();

  break; case FD::P:
    mScale = item.width;

  break; case FD::BN:
    mZeros = false;

  break; case FD::BZ:
    mZeros = true;

  break; case FD::DOLLAR:
    mIn->keep_open();

  break; case FD::TEXT: case FD::HOLLERITH:
    fail(IoError::FORMAT, "a format for input cannot contain text");

  break; default:
    break;                      // S, SP and SS matter for output only
  }
}

void FormatInput::next_record() {
  if (mIn->ready()) mIn->next_record();
  else fail(mIn->status());
}

bool FormatInput::take(s::size_t width, bool number, Field& field) {
  if (not mIn->ready()) {
    fail(mIn->status());
    return false;
  }
  if (mIn->is_over() and width != 0) {
    fail(IoError::END_OF_FILE, "the input has more characters than the "
         "record");
    return false;
  }
  field.text = mIn->peek(width);
  s::size_t comma = number ? field.text.find(',') : s::string_view::npos;
  if (comma != s::string_view::npos) {
    field.text = field.text.substr(0, comma);
    mIn->take(comma + 1);
  } else {
    mIn->take(width);
  }
  field.missing = width - field.text.size();
  return true;
}

// ------------------------------------------------------------------
// items
// ------------------------------------------------------------------

void FormatInput::item(TY type, s::size_t size, unsigned char* to) {
  if (type == TY::COMPLEX) {
    item(TY::REAL, size / 2, to);
    return item(TY::REAL, size / 2, to + size / 2);
  }
  const FormatItem* item = next_descriptor();
  if (item == nullptr) return;
  use_descriptor();
  bool real = type == TY::REAL or type == TY::DOUBLE;
  FD kind = item->kind;
  if (kind == FD::G)
    kind = type == TY::INTEGER ? FD::I : type == TY::LOGICAL ? FD::L
         : type == TY::CHARACTER ? FD::A : FD::F;
  if (item->width <= 0 and item->kind != FD::A and item->kind != FD::L)
    return fail(IoError::FORMAT, "the edit descriptor " +
                format_items_text({}, {item, 1}) +
                " needs a width for input");
  // the bits that B, O, Z and L store in a CHARACTER item are its first byte
  unsigned char unused;
  unsigned char* bits = size == 0 ? &unused : to;
  s::size_t count = type == TY::CHARACTER ? 1 : size;
  switch (kind) {
  case FD::I:
    if (type != TY::INTEGER) return wrong_item(*item, type_name(type));
    get_integer(*item, size, 10, to);

  break; case FD::B:
    get_integer(*item, count, 2, bits);

  break; case FD::O:
    get_integer(*item, count, 8, bits);

  break; case FD::Z:
    get_integer(*item, count, 16, bits);

  break; case FD::L:
    get_logical(*item, count, bits);

  break; case FD::A:
    get_text(*item, size, to);

  break; default:
    if (not real) return wrong_item(*item, type_name(type));
    get_real(*item, size, to);
  }
  if (mIn->is_kept() and mIn->hit_end())
    fail(IoError::END_OF_RECORD, "the record ends within a field, which '$' "
         "does not allow");
  advance(false);
}

void FormatInput::bad_value(s::string_view text, s::string_view what) {
  s::string shown(text.substr(0, MAX_SHOWN));
  if (text.size() > MAX_SHOWN) shown += "...";
  fail(IoError::READ_VALUE, "'" + shown + "' is not " + s::string(what));
}

// Blanks in front are nothing, others zeros (BZ) or nothing; so are those
// that are missing. A sign with blanks after it is zero, one with nothing
// after it an error.
void FormatInput::get_integer(
    const FormatItem& item,
    s::size_t size,
    int base,
    unsigned char* to)
{
  static constexpr s::string_view WHAT = "an integer";
  Field field;
  if (not take(static_cast<s::size_t>(item.width), true, field)) return;
  s::string_view text = skip_blanks(field.text);
  if (text.empty()) return store_int(to, size, 0);
  bool negative = text.front() == '-';
  if (negative or text.front() == '+') text.remove_prefix(1);
  if (text.empty()) return bad_value(field.text, WHAT);
  // of the kind; bits may be any
  s::uint64_t most = UINT64_MAX >> (64 - 8 * size + (base == 10 ? 1 : 0));
  if (base == 10 and negative) ++most;
  auto radix = static_cast<s::uint64_t>(base);
  s::uint64_t value = 0;
  auto add = [&](s::uint64_t digit) {
    if (value > most / radix or value * radix > most - digit) return false;
    value = value * radix + digit;
    return true;
  };
  bool fits = true;
  for (char c : text) {
    // a record of a direct access file that was never written
    if (c == '\0') break;
    if (c == ' ' and not mZeros) continue;
    int digit = c == ' ' ? 0 : digit_value(c);
    if (digit >= base) return bad_value(field.text, WHAT);
    fits = add(static_cast<s::uint64_t>(digit));
    if (not fits) break;
  }
  // ends soon: the value stays zero or grows beyond its kind
  if (mZeros and value != 0)
    for (s::size_t i = 0; i < field.missing and fits; ++i)
      fits = add(0);
  if (not fits)
    return fail(IoError::READ_OVERFLOW, "the value '" +
                s::string(text.substr(0, MAX_SHOWN)) + "' is too large for "
                "its item of " + s::to_string(size) + " bytes");
  if (negative) value = 0 - value;
  store_int(to, size, static_cast<s::int64_t>(value));
}

void FormatInput::get_logical(
    const FormatItem& item,
    s::size_t size,
    unsigned char* to)
{
  Field field;
  if (not take(static_cast<s::size_t>(s::max(item.width, 1)), true, field))
    return;
  s::string_view text = skip_blanks(field.text);
  if (text.starts_with('.')) text.remove_prefix(1);
  char first = text.empty() ? '\0' : upper(text.front());
  if (first != 'T' and first != 'F')
    return bad_value(field.text, "a LOGICAL value");
  store_int(to, size, first == 'T' ? 1 : 0);
}

// The last characters of a field longer than the item, blanks after a
// shorter one.
void FormatInput::get_text(
    const FormatItem& item,
    s::size_t size,
    unsigned char* to)
{
  Field field;
  s::size_t width = item.width > 0 ? static_cast<s::size_t>(item.width)
                                   : size;
  if (not take(width, false, field)) return;
  s::string_view text = field.text;
  if (text.size() > size) text.remove_prefix(text.size() - size);
  // the item may be a part of the internal file
  s::memmove(to, text.data(), text.size());
  s::memset(to + text.size(), ' ', size - text.size());
}

// INF, INFINITY or NAN; NAN may have letters and digits in parentheses. After
// a blank, or the parentheses, more letters, digits and blanks do not matter.
// Under BZ blanks are as digits.
bool FormatInput::special_number(s::string_view text, bool negative) {
  bool nan = starts_with_word(text, "NAN");
  if (not nan and not starts_with_word(text, "INF")) return false;
  text.remove_prefix(starts_with_word(text, "INFINITY") ? 8 : 3);
  mNumber = negative ? "-" : "";
  mNumber += nan ? "nan" : "inf";
  if (text.empty()) return true;
  if (not mZeros and text.front() == ' ') text = skip_blanks(text);
  else if (not nan or text.front() != '(') return false;
  if (nan and text.starts_with('(')) {
    s::size_t last = text.find(')');
    if (last == s::string_view::npos or
        not s::all_of(text.begin() + 1,
                      text.begin() + static_cast<s::ptrdiff_t>(last),
                      [&](char c) {
                        return is_letter_or_digit(c) or (c == ' ' and mZeros);
                      }))
      return false;
    text.remove_prefix(last + 1);
  }
  return s::all_of(text.begin(), text.end(), [](char c) {
    return is_letter_or_digit(c) or c == ' ';
  });
}

// A number has digits with a decimal point or without, which then is before
// the last digits ones, and an exponent or none, which then is -kP. Without
// digits it is zero.
bool FormatInput::real_number(s::string_view text, s::int32_t digits) {
  mNumber.clear();
  text = skip_blanks(text);
  bool negative = text.starts_with('-');
  if (negative or text.starts_with('+')) text = skip_blanks(text.substr(1));
  if (text.empty()) {
    mNumber = "0";
    return true;
  }
  if (upper(text.front()) == 'I' or upper(text.front()) == 'N')
    return special_number(text, negative);
  if (negative) mNumber = "-";
  s::size_t sign = mNumber.size();
  bool point = false;
  s::size_t at = 0;
  for (; at < text.size(); ++at) {
    char c = text[at];
    if (c == ' ') {
      if (mZeros) mNumber += '0';
    } else if (c >= '0' and c <= '9') {
      mNumber += c;
    } else if (c == '.' and not point) {
      mNumber += c;
      point = true;
    } else {
      break;
    }
  }
  s::int64_t exponent = 0;
  if (at == text.size()) {
    exponent = -s::int64_t{mScale};
  } else {
    char mark = upper(text[at]);
    bool marked = mark == 'E' or mark == 'D' or mark == 'Q';
    text = marked ? skip_blanks(text.substr(at + 1)) : text.substr(at);
    bool minus = text.starts_with('-');
    if (minus or text.starts_with('+')) text.remove_prefix(1);
    else if (not marked) return false;
    if (text.empty()) return false;
    for (char c : text) {
      if (c == ' ' and not mZeros) continue;
      if (c != ' ' and (c < '0' or c > '9')) return false;
      exponent = 10 * exponent + (c == ' ' ? 0 : c - '0');
      if (exponent > INT32_MAX) return false;
    }
    if (minus) exponent = -exponent;
  }
  if (not point) exponent -= digits;
  if (exponent > MAX_EXPONENT or exponent < -MAX_EXPONENT) return false;
  // strtod wants a digit
  if (mNumber.size() == sign + (point ? 1 : 0)) mNumber.insert(sign, "0");
  mNumber += 'e';
  mNumber += s::to_string(exponent);
  return true;
}

// Too large a value is an infinity, too small a one zero.
void FormatInput::get_real(
    const FormatItem& item,
    s::size_t size,
    unsigned char* to)
{
  Field field;
  if (not take(static_cast<s::size_t>(item.width), true, field)) return;
  if (not real_number(field.text, s::max(item.digits, 0)))
    return bad_value(field.text, "a number");
  if (size == 4) store_as(to, s::strtof(mNumber.c_str(), nullptr));
  else store_as(to, s::strtod(mNumber.c_str(), nullptr));
}

} // namespace f77i
