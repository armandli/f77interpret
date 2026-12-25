#include <format.h>

#include <cctype>
#include <cstddef>
#include <cstdint>

#include <optional>
#include <string>
#include <utility>

namespace f77i {

namespace {

constexpr s::int32_t ABSENT = -1;

struct FormatError {
  s::string message;
};

// The token before the current one decides where ',', ')', '$' and the
// item after kP may stand (gfortran: "Missing item", "Comma required after
// P descriptor").
enum class Prev : s::uint8_t { OPEN, COMMA, ITEM, SEPARATOR, SCALE };

// gfortran accepts a repeat count on these, including the meaningless 2T5,
// 2S and 2BN.
bool repeatable(FD kind) {
  switch (kind) {
  case FD::X: case FD::COLON: case FD::P: case FD::DOLLAR: case FD::TEXT:
  case FD::HOLLERITH:
    return false;

  default:
    return true;
  }
}

// may follow kP without a comma (gfortran)
bool scaled_ok(FD kind) {
  return kind == FD::F or kind == FD::E or kind == FD::EN or
         kind == FD::ES or kind == FD::D or kind == FD::G or
         kind == FD::SLASH;
}

const char* kind_name(FD kind) {
  switch (kind) {
  case FD::I:      return "I";
  case FD::B:      return "B";
  case FD::O:      return "O";
  case FD::Z:      return "Z";
  case FD::F:      return "F";
  case FD::E:      return "E";
  case FD::EN:     return "EN";
  case FD::ES:     return "ES";
  case FD::D:      return "D";
  case FD::G:      return "G";
  case FD::L:      return "L";
  case FD::A:      return "A";
  case FD::X:      return "X";
  case FD::T:      return "T";
  case FD::TL:     return "TL";
  case FD::TR:     return "TR";
  case FD::SLASH:  return "/";
  case FD::COLON:  return ":";
  case FD::S:      return "S";
  case FD::SP:     return "SP";
  case FD::SS:     return "SS";
  case FD::P:      return "P";
  case FD::BN:     return "BN";
  case FD::BZ:     return "BZ";
  case FD::DOLLAR: return "$";
  default:         return "";
  }
}

char upper(char c) {
  return static_cast<char>(s::toupper(static_cast<unsigned char>(c)));
}

bool is_digit(char c) {
  return s::isdigit(static_cast<unsigned char>(c)) != 0;
}

// Recursive descent would recurse once per nesting level; the open groups
// are an explicit stack instead.
struct FormatParser {
  FormatParser(s::string_view text, FormatSource source)
    : mItems(), mGroups(), mText(text), mPos(0), mSource(source) {}

  s::vector<FormatItem> parse();
  // characters read
  s::size_t position() const { return mPos; }

protected:
  [[noreturn]] void fail(s::string msg) const {
    throw FormatError{s::move(msg)};
  }
  // next character that is not a blank (a form feed is one too, as in
  // the code field), '\0' at the end
  char next() {
    while (mPos < mText.size() and
           (mText[mPos] == ' ' or mText[mPos] == '\t' or mText[mPos] == '\f'))
      ++mPos;
    return mPos < mText.size() ? mText[mPos] : '\0';
  }
  s::optional<s::int32_t> number();
  s::int32_t required_number(const char* what) {
    s::optional<s::int32_t> n = number();
    if (not n) fail(s::string(what) + " in the format");
    return *n;
  }
  Prev parse_item(Prev prev);
  void parse_letters(FormatItem& item);
  void parse_width_digits(FormatItem& item);
  void parse_exponent(FormatItem& item);
  void parse_text(FormatItem& item);
  void parse_hollerith(FormatItem& item, s::int32_t count);

private:
  s::vector<FormatItem> mItems;
  s::vector<s::size_t> mGroups;  // indexes of the open GROUP items
  s::string_view mText;
  s::size_t mPos;
  FormatSource mSource;
};

s::vector<FormatItem> FormatParser::parse() {
  if (next() != '(') fail("a format must start with '('");
  ++mPos;
  Prev prev = Prev::OPEN;
  while (true) {
    char c = next();
    if (c == '\0') fail("unexpected end of the format (missing ')')");
    if (c == ')') {
      ++mPos;
      if (prev == Prev::COMMA and mSource != FormatSource::RUN_TIME)
        fail("missing item after ',' in the format");
      if (mGroups.empty()) break;
      if (prev == Prev::OPEN) fail("empty group in the format");
      s::size_t start = mGroups.back();
      mItems[start].length =
          static_cast<s::uint32_t>(mItems.size() - start - 1);
      mGroups.pop_back();
      prev = Prev::SEPARATOR;
      continue;
    }
    if (c == ',') {
      if (prev == Prev::OPEN or prev == Prev::COMMA)
        fail("unexpected ',' in the format");
      ++mPos;
      prev = Prev::COMMA;
      continue;
    }
    prev = parse_item(prev);
  }
  if (mSource == FormatSource::STATEMENT and next() != '\0')
    fail("unexpected text after the format");
  return s::move(mItems);
}

// Digits with blanks between them ignored; nullopt when there is no digit.
s::optional<s::int32_t> FormatParser::number() {
  if (not is_digit(next())) return s::nullopt;
  s::int32_t value = 0;
  while (is_digit(next())) {
    if (__builtin_mul_overflow(value, 10, &value) or
        __builtin_add_overflow(value, mText[mPos] - '0', &value))
      fail("number too large in the format (the limit is 2147483647)");
    ++mPos;
  }
  return value;
}

// One item: [r] descriptor, [r] (group), kP, 'text', nHtext or $.
Prev FormatParser::parse_item(Prev prev) {
  FormatItem item{1, ABSENT, ABSENT, ABSENT, 0, 0, FD::GROUP};
  char c = next();
  s::optional<s::int32_t> count;
  if (c == '+' or c == '-') {
    ++mPos;
    count = number();
    if (not count)
      fail(s::string("expected a scale factor after '") + c + "' in the "
           "format");
    if (c == '-') count = -*count;
    if (upper(next()) != 'P')
      fail("expected P after a signed scale factor in the format");
  } else {
    count = number();
  }
  c = next();
  Prev after = Prev::ITEM;
  if (c == '(') {
    ++mPos;
    after = Prev::OPEN;
  } else if (c == '\'' or c == '"') {
    if (count) fail("repeat count before a character constant in the format");
    parse_text(item);
    after = Prev::SEPARATOR;
  } else if (upper(c) == 'H') {
    // gfortran -std=legacy accepts some H without a count, inconsistently
    // (ADR-032)
    if (not count)
      fail("H edit descriptor without a count is not supported in the "
           "format");
    ++mPos;
    parse_hollerith(item, *count);
    count.reset();
    after = Prev::SEPARATOR;
  } else if (c == '$') {
    ++mPos;
    item.kind = FD::DOLLAR;
    // gfortran reads "I5$" as a name: '$' must follow a separator
    if (prev == Prev::ITEM and mSource != FormatSource::RUN_TIME)
      fail("'$' must be separated from the preceding edit descriptor by a "
           "comma");
    after = Prev::SEPARATOR;
  } else if (c == '/' or c == ':') {
    ++mPos;
    item.kind = c == '/' ? FD::SLASH : FD::COLON;
    after = Prev::SEPARATOR;
  } else if (s::isalpha(static_cast<unsigned char>(c))) {
    parse_letters(item);
  } else if (c == '\0' or c == ')' or c == ',') {
    fail(count ? "expected an edit descriptor after " +
                     s::to_string(*count) + " in the format"
               : s::string("unexpected end of the format"));
  } else if (c == '*') {
    fail("unlimited format repeat '*' (Fortran 2008) is not supported");
  } else {
    fail(s::string("unexpected '") + c + "' in the format");
  }

  if (prev == Prev::SCALE and not scaled_ok(item.kind))
    fail("comma required after a P descriptor in the format");
  if (item.kind == FD::P) {
    if (not count) fail("P descriptor requires a scale factor in the format");
    item.width = *count;
    after = Prev::SCALE;
  } else if (item.kind == FD::X) {
    if (count and *count == 0) fail("X needs a positive count in the format");
    item.width = count.value_or(1);
  } else if (count) {
    if (not repeatable(item.kind))
      fail(s::string("repeat count before '") + kind_name(item.kind) +
           "' in the format");
    if (*count == 0) fail("zero repeat count in the format");
    item.repeat = *count;
  }
  if (item.kind == FD::GROUP) mGroups.push_back(mItems.size());
  mItems.push_back(item);
  return after;
}

// A descriptor named by letters, with its width and digits, into item.
// Compound names are looked for only after their first letter, as gfortran
// does: "AB5" is A then B5.
void FormatParser::parse_letters(FormatItem& item) {
  static constexpr s::string_view LETTERS = "IOZFGLAXP";
  static constexpr FD KINDS[] = {
    FD::I, FD::O, FD::Z, FD::F, FD::G, FD::L, FD::A, FD::X, FD::P,
  };
  char first = upper(mText[mPos++]);
  char second = upper(next());
  auto take = [&](FD kind) {
    ++mPos;
    return kind;
  };
  FD kind = FD::GROUP;
  switch (first) {
  case 'B':
    kind = second == 'N' ? take(FD::BN) : second == 'Z' ? take(FD::BZ)
                                                        : FD::B;

  break; case 'E':
    kind = second == 'N' ? take(FD::EN) : second == 'S' ? take(FD::ES)
                                                        : FD::E;

  break; case 'S':
    kind = second == 'P' ? take(FD::SP) : second == 'S' ? take(FD::SS)
                                                        : FD::S;

  break; case 'T':
    kind = second == 'L' ? take(FD::TL) : second == 'R' ? take(FD::TR)
                                                        : FD::T;

  break; case 'D':
    if (second == 'C' or second == 'P' or second == 'T')
      fail(s::string("Fortran 2003 edit descriptor 'D") + second +
           "' is not supported");
    kind = FD::D;

  break; case 'R':
    if (s::string_view("UDNZCP").find(second) != s::string_view::npos)
      fail(s::string("Fortran 2003 edit descriptor 'R") + second +
           "' is not supported");
    fail("unexpected 'R' in the format");

  break; default:
    s::size_t simple = LETTERS.find(first);
    if (simple == s::string_view::npos)
      fail(s::string("unexpected '") + first + "' in the format");
    kind = KINDS[simple];
  }

  item.kind = kind;
  switch (kind) {
  case FD::I: case FD::B: case FD::O: case FD::Z: case FD::F: case FD::E:
  case FD::EN: case FD::ES: case FD::D: case FD::G:
    parse_width_digits(item);

  break; case FD::L:
    item.width = number().value_or(ABSENT);

  break; case FD::A:
    item.width = number().value_or(ABSENT);
    if (item.width == 0) fail("zero width for A in the format");

  break; case FD::T: case FD::TL: case FD::TR:
    item.width = number().value_or(0);
    if (item.width == 0)
      fail(s::string(kind_name(kind)) + " needs a positive column in the "
           "format");

  break; default:
    break;
  }
}

// w [.d] after I, B, O, Z (.d is m) and F, E, EN, ES, D, G (with [Ee] after
// .d except for F). gfortran -std=legacy accepts Fw, Ew, Dw, Gw without d.
void FormatParser::parse_width_digits(FormatItem& item) {
  item.width = required_number("nonnegative width required");
  if (next() == '.') {
    ++mPos;
    item.digits = required_number("digits required after '.'");
  }
  if (item.kind != FD::I and item.kind != FD::B and item.kind != FD::O and
      item.kind != FD::Z and item.kind != FD::F)
    parse_exponent(item);
  if (item.kind == FD::G and item.width == 0 and item.digits == 0 and
      mSource != FormatSource::RUN_TIME)
    fail("G0 needs a positive number of digits in the format");
}

// Ee after Ew.d, Dw.d, Gw.d, ENw.d, ESw.d; 'E' followed by N or S starts
// the next descriptor instead.
void FormatParser::parse_exponent(FormatItem& item) {
  if (item.digits == ABSENT or upper(next()) != 'E') return;
  s::size_t at = mPos;
  ++mPos;
  char c = upper(next());
  if (c == 'N' or c == 'S') {
    mPos = at;
    return;
  }
  item.exponent = required_number("exponent width required after E");
  if (item.kind == FD::G and item.width == 0 and
      mSource != FormatSource::RUN_TIME)
    fail("G0 takes no exponent width in the format");
}

void FormatParser::parse_text(FormatItem& item) {
  char quote = mText[mPos];
  s::size_t i = mPos + 1;
  while (true) {
    if (i >= mText.size())
      fail("unterminated character constant in the format");
    if (mText[i] == quote) {
      if (i + 1 < mText.size() and mText[i + 1] == quote) {
        i += 2;
        continue;
      }
      break;
    }
    ++i;
  }
  item.kind = FD::TEXT;
  item.offset = static_cast<s::uint32_t>(mPos);
  item.length = static_cast<s::uint32_t>(i + 1 - mPos);
  mPos = i + 1;
}

// The count characters after H, blanks included.
void FormatParser::parse_hollerith(FormatItem& item, s::int32_t count) {
  if (count <= 0) fail("Hollerith count must be positive in the format");
  if (mText.size() - mPos < static_cast<s::size_t>(count))
    fail("Hollerith text shorter than its count in the format");
  item.kind = FD::HOLLERITH;
  item.offset = static_cast<s::uint32_t>(mPos);
  item.length = static_cast<s::uint32_t>(count);
  mPos += static_cast<s::size_t>(count);
}

} // namespace

s::expected<s::vector<FormatItem>, s::string> parse_format(
    s::string_view text,
    FormatSource source,
    s::size_t* length)
{
  try {
    FormatParser parser(text, source);
    s::vector<FormatItem> items = parser.parse();
    if (length != nullptr) *length = parser.position();
    return items;
  } catch (const FormatError& e) {
    return s::unexpected(e.message);
  }
}

s::string format_items_text(
    s::string_view spec,
    s::span<const FormatItem> items)
{
  s::string out;
  // index past the last item of each open group
  s::vector<s::size_t> ends;
  for (s::size_t i = 0; i < items.size(); ++i) {
    const FormatItem& item = items[i];
    if (not out.empty() and out.back() != '(') out += ',';
    if (item.repeat != 1) out += s::to_string(item.repeat);
    switch (item.kind) {
    case FD::GROUP:
      out += '(';

    break; case FD::TEXT:
      out += spec.substr(item.offset, item.length);

    break; case FD::HOLLERITH:
      out += s::to_string(item.length) + "H";
      out += spec.substr(item.offset, item.length);

    break; case FD::X: case FD::P:
      out += s::to_string(item.width) + kind_name(item.kind);

    break; default:
      out += kind_name(item.kind);
      if (item.width != ABSENT) out += s::to_string(item.width);
      if (item.digits != ABSENT) out += "." + s::to_string(item.digits);
      if (item.exponent != ABSENT) out += "E" + s::to_string(item.exponent);
    }
    if (item.kind == FD::GROUP) ends.push_back(i + 1 + item.length);
    while (not ends.empty() and ends.back() == i + 1) {
      out += ')';
      ends.pop_back();
    }
  }
  return out;
}

} // namespace f77i
