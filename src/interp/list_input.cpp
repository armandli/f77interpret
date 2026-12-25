#include <list_input.h>

#include <cmath>
#include <cstdlib>
#include <cstring>

#include <algorithm>
#include <limits>

#include <arith.h>

namespace f77i {

namespace {

bool is_digit(char c) { return c >= '0' and c <= '9'; }

bool is_separator(int c) {
  switch (c) {
  case ' ': case '\t': case ',': case '/': case ';': case '\r': case '\n':
    return true;
  default:
    return false;
  }
}

} // namespace

void ListInput::begin(RecordReader& in) {
  start(in);
  mRepeat = 0;
  mOpen = mLooked = mAtNewline = mAtEnd = false;
  mComma = mNullNext = mComplete = false;
}

// ------------------------------------------------------------------
// characters
// ------------------------------------------------------------------

bool ListInput::open_line() {
  mAtEnd = mAtEnd or not mIn->open_line();
  if (mAtEnd) return false;
  s::string_view line = mIn->peek(SIZE_MAX);
  mAt = mStart = line.data();
  mEnd = mAt + line.size();
  mOpen = true;
  return true;
}

void ListInput::end_line() {
  mIn->next_record();
  mOpen = false;
}

void ListInput::take() {
  mLooked = false;
  if (not mOpen) return;
  // an internal file may have a newline within a record
  mAtNewline = mAt == mEnd or *mAt == '\n';
  if (mAt == mEnd) end_line();
  else ++mAt;
}

int ListInput::skip_blanks() {
  for (;;) {
    int c = peek();
    if (c != ' ' and c != '\t' and c != '\r') return c;
    take();
  }
}

int ListInput::skip_lines() {
  int c = skip_blanks();
  while (c == '\n') {
    take();
    c = skip_blanks();
  }
  return c;
}

// ------------------------------------------------------------------
// separators
// ------------------------------------------------------------------

void ListInput::separator() {
  mComma = false;
  int c = peek();
  if (c == ' ' or c == '\t') {
    c = skip_blanks();
    if (c == ';') {             // as two commas (libgfortran)
      take();
      mComma = mNullNext = true;
      return;
    }
  }
  switch (c) {
  case ',':
    take();
    mComma = true;
    skip_blanks();

  break; case ';':
    fail_here("a semicolon does not separate the values of list-directed "
              "input");

  break; case '/':
    take();
    mComplete = true;

  break; case '\r':
    take();
    if (peek() == '\n') take();

  break; case '\n':
    take();

  break; default:
    break;
  }
}

// A comma after the end of the line belongs to the separator if that had
// none before.
void ListInput::finish_separator() {
  for (;;) {
    int c = skip_lines();
    if (c == '/') {
      take();
      mComplete = true;
    }
    if (c != ',' or mComma) return;
    take();
    if (skip_blanks() != '\n') return;
  }
}

bool ListInput::start_value() {
  bool new_line = mAtNewline;
  if (skip_blanks() == '\n' or new_line) finish_separator();
  return not mComplete;
}

// ------------------------------------------------------------------
// items
// ------------------------------------------------------------------

void ListInput::item(TY type, s::size_t size, unsigned char* to) {
  if (failed()) return;
  if (mRepeat == 0) {
    if (mComplete) return;
    if (mNullNext) {
      mNullNext = false;
      skip_blanks();
      return;
    }
    if (not start_value()) return;
    read(type, size, to);
    if (failed()) return;
  } else if (mType != TY::UNKNOWN and
             (mType != type or (type != TY::CHARACTER and mSize != size))) {
    return fail_here("a repeated value has another type than its item");
  }
  --mRepeat;
  if (mType == TY::UNKNOWN) return;
  if (mType != TY::CHARACTER) {
    s::memcpy(to, mValue, size);
    return;
  }
  s::size_t length = s::min(size, mText.size());
  s::memcpy(to, mText.data(), length);
  s::memset(to + length, ' ', size - length);
}

void ListInput::finish() {
  if (failed()) return;
  // without items the statement reads a line nevertheless
  if (not mOpen and not mAtNewline and not mAtEnd and not open_line())
    return fail_end();
  if (mOpen) end_line();
}

void ListInput::read(TY type, s::size_t size, unsigned char* to) {
  bool real = type == TY::REAL or type == TY::DOUBLE;
  mType = TY::UNKNOWN;
  mRepeat = 1;
  int c = peek();
  mStart = mAt;
  if (c == END) return fail_end();
  if (real and c == ';') return bad_value("a number");
  if (not repeat(type)) return;
  c = peek();
  if (is_separator(c) and (c != ';' or type != TY::CHARACTER))
    return separator();
  mSize = size;
  if (type == TY::CHARACTER) {
    text();
  } else if (type == TY::INTEGER) {
    integer(size);
  } else if (type == TY::LOGICAL) {
    logical(size);
  } else if (real) {
    number(size, to, false);
    if (not failed()) separator();
  } else {
    complex(size, to);
  }
  if (failed()) return;
  mType = type;
  if (real or type == TY::COMPLEX) s::memcpy(mValue, to, size);
}

bool ListInput::repeat(TY type) {
  // such a value starts with no digit, so libgfortran looks at none after
  // those that are too many
  bool only = type == TY::LOGICAL or type == TY::COMPLEX;
  s::int64_t count = 0;
  const char* p = mAt;
  for (; p != mEnd and is_digit(*p) and (not only or count <= MAX_REPEAT); ++p)
    count = s::min(10 * count + (*p - '0'), MAX_REPEAT + 1);
  bool ended = p != mAt and p != mEnd and *p == '*';
  if (not ended and (not only or count <= MAX_REPEAT)) return true;
  pass(count > MAX_REPEAT and only ? p : p + 1);
  mLooked = false;
  if (count > 0 and count <= MAX_REPEAT) {
    mRepeat = static_cast<s::int32_t>(count);
    return true;
  }
  fail_here(count == 0 ? "a repeat count is zero"
                       : "a repeat count is larger than 200000000");
  return false;
}

void ListInput::integer(s::size_t size) {
  const char* p = mAt;
  bool negative = p != mEnd and *p == '-';
  if (p != mEnd and (negative or *p == '+')) ++p;
  const char* digits = p;
  s::uint64_t most = (UINT64_MAX >> (65 - 8 * size)) + (negative ? 1 : 0);
  s::uint64_t value = 0;
  bool fits = true;
  for (; p != mEnd and is_digit(*p); ++p) {
    auto digit = static_cast<s::uint64_t>(*p - '0');
    fits = fits and value <= most / 10 and 10 * value <= most - digit;
    if (fits) value = 10 * value + digit;
  }
  pass(p);
  if (p == digits or not is_separator(peek())) return bad_value("an integer");
  separator();
  if (failed()) return;
  if (not fits)
    return fail_here("an integer is too large for its item of " +
                     s::to_string(size) + " bytes");
  store_int(mValue, size, static_cast<s::int64_t>(negative ? 0 - value
                                                           : value));
}

// T or F, or these after a point; other characters may follow.
void ListInput::logical(s::size_t size) {
  bool point = peek() == '.';
  if (point) take();
  int c = peek();
  bool value = c == 'T' or c == 't';
  if (not value and c != 'F' and c != 'f') return bad_value("a LOGICAL value");
  const char* p = s::find_if(mAt, mEnd, is_separator);
  bool word = p - mAt > 1 and not point;
  pass(p);
  if (word and peek() == ';') {         // libgfortran takes it here
    take();
    mComma = true;
    skip_blanks();
  } else {
    separator();
  }
  if (not failed()) store_int(mValue, size, value ? 1 : 0);
}

void ListInput::complex(s::size_t size, unsigned char* to) {
  static constexpr s::string_view WHAT = "a COMPLEX value";
  if (peek() != '(') return bad_value(WHAT);
  take();
  skip_lines();
  number(size / 2, to, true);
  if (failed()) return;
  if (skip_lines() != ',') return bad_value(WHAT);
  take();
  skip_lines();
  number(size / 2, to + size / 2, true);
  if (failed()) return;
  if (skip_lines() != ')') return bad_value(WHAT);
  take();
  if (not is_separator(peek())) return bad_value(WHAT);
  separator();
}

void ListInput::text() {
  mText.clear();
  int c = peek();
  if (c == '\'' or c == '"') {
    quoted_text(static_cast<char>(c));
    if (failed()) return;
  } else {
    const char* p = s::find_if(mAt, mEnd, [](char at) {
      return is_separator(at) and at != ';';
    });
    mText.assign(mAt, p);
    pass(p);
  }
  separator();
}

// Goes on over the ends of lines, which are no part of the value. The end of
// the file ends it, too.
void ListInput::quoted_text(char quote) {
  take();
  while (peek() != END) {
    const char* p = s::find(mAt, mEnd, quote);
    s::string_view part(mAt, static_cast<s::size_t>(p - mAt));
    for (s::size_t end; (end = part.find_first_of("\r\n")) != part.npos;
         part.remove_prefix(end + 1))
      mText += part.substr(0, end);
    mText += part;
    pass(p);
    bool line_ends = p == mEnd;
    take();
    if (line_ends) continue;
    int c = peek();
    if (c != static_cast<unsigned char>(quote)) {
      if (not is_separator(c))
        fail_here("no separator follows a quoted text");
      return;
    }
    mText += quote;
    take();
  }
}

// ------------------------------------------------------------------
// numbers
// ------------------------------------------------------------------

const char* ListInput::scan_number(const char* p, bool& valid) {
  valid = false;
  const char* from = p;
  bool point = false;
  for (; p != mEnd and (is_digit(*p) or (*p == '.' and not point)); ++p)
    point = point or *p == '.';
  if (p == from or (p != mEnd and *p == '.')) return p;
  mNumber.append(from, p);
  if (p != mEnd) {
    char mark = upper(*p);
    bool marked = mark == 'E' or mark == 'D' or mark == 'Q';
    if (marked) ++p;
    if (marked or mark == '+' or mark == '-') {
      mNumber += 'e';
      if (p != mEnd and (*p == '+' or *p == '-')) mNumber += *p++;
      from = p;
      while (p != mEnd and is_digit(*p))
        ++p;
      if (p == from) return p;
      mNumber.append(from, p);
    }
  }
  valid = true;
  return p;
}

const char* ListInput::scan_special(const char* p, bool& valid) {
  s::string_view text(p, static_cast<s::size_t>(mEnd - p));
  valid = true;
  if (starts_with_word(text, "INFINITY")) {
    mNumber += "inf";
    return p + 8;
  }
  bool nan = starts_with_word(text, "NAN");
  mNumber += nan ? "nan" : "inf";
  if (nan or starts_with_word(text, "INF")) {
    p += 3;
    if (not nan or p == mEnd or *p != '(') return p;
    p = s::find_if(p, mEnd,
                   [](char c) { return c == ')' or is_separator(c); });
    if (p != mEnd and *p == ')') return p + 1;
  }
  valid = false;
  return p;
}

// Too large a value is an infinity, too small a one zero.
void ListInput::number(s::size_t size, unsigned char* to, bool part) {
  static constexpr s::string_view WHAT = "a number";
  if (peek() == END) return bad_value(WHAT);
  mNumber.clear();
  const char* p = mAt;
  if (p != mEnd and (*p == '+' or *p == '-')) mNumber += *p++;
  char first = p == mEnd ? '\0' : upper(*p);
  bool valid;
  p = first == 'I' or first == 'N' ? scan_special(p, valid)
                                   : scan_number(p, valid);
  pass(p);
  if (not valid or (not part and not is_separator(peek())))
    return bad_value(WHAT);
  const char* from = mNumber.c_str();
  char* end;
  if (size == 4) store_as(to, s::strtof(from, &end));
  else store_as(to, s::strtod(from, &end));
  // a point without digits, which is zero nevertheless (libgfortran)
  if (end == from) bad_value(WHAT);
}

// ------------------------------------------------------------------
// errors
// ------------------------------------------------------------------

void ListInput::bad_value(s::string_view what) {
  if (mOpen and mAt == mEnd and mIn->ends_file()) {
    take();
    peek();
  }
  if (not mOpen) return fail_end();
  const char* end = s::find_if(mAt, mEnd, is_separator);
  s::string_view shown(mStart, static_cast<s::size_t>(end - mStart));
  InputEditor::bad_value(shown, what);
  end_line();
}

void ListInput::fail_here(s::string message) {
  if (mLooked) take();
  if (mOpen) {
    s::string_view rest = mIn->peek(SIZE_MAX);
    mIn->move_to(static_cast<s::size_t>(mAt - rest.data()));
  }
  fail(IoError::READ_VALUE, s::move(message));
}

} // namespace f77i
