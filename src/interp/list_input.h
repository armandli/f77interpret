#ifndef F77INTERPRET_INTERP_LIST_INPUT_H
#define F77INTERPRET_INTERP_LIST_INPUT_H

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include <alias.h>
#include <fun_type.h>
#include <input_editor.h>

namespace f77i {

// List-directed input with the values libgfortran reads (ADR-056). A value
// ends at a separator: a blank, tab, comma, slash or the end of a line. It is
// kept, because r* gives it to r items. A line is looked up when its first
// character is needed, so that a READ waits for no line it has no item for.
struct ListInput final : InputEditor {
  void begin(RecordReader& in);

  void item(TY type, s::size_t size, unsigned char* to) override;
  void finish() override;

private:
  static constexpr int END = -1;        // for a character: no more lines
  static constexpr s::int64_t MAX_REPEAT = 200000000;   // libgfortran's

  // The next character, which take() passes; '\n' at the end of a line.
  int peek() {
    mLooked = true;
    if (not mOpen and not open_line()) return END;
    return mAt == mEnd ? '\n' : static_cast<unsigned char>(*mAt);
  }
  void take();
  // passes the characters of the line before at
  void pass(const char* at) {
    mAt = at;
    mAtNewline = false;
  }
  bool open_line();
  void end_line();
  // passes blanks, and with them the ends of lines; the character after them
  int skip_blanks();
  int skip_lines();

  // Goes to the next value; false if a slash ends the statement before it.
  bool start_value();
  // What follows a value, but no line after its own.
  void separator();
  // What is left of a separator that the end of a line interrupted.
  void finish_separator();

  // Reads a value for an item of this type and size; the one of a number may
  // go to its place at once.
  void read(TY type, s::size_t size, unsigned char* to);
  // Takes r*, if there is one; false after an error.
  bool repeat(TY type);
  void integer(s::size_t size);
  void logical(s::size_t size);
  void complex(s::size_t size, unsigned char* to);
  void text();
  void quoted_text(char quote);
  // a REAL value or part of a COMPLEX one, which any character ends
  void number(s::size_t size, unsigned char* to, bool part);
  // The digits, point and exponent at p in the form of strtod, in mNumber.
  // Where they end, or the character that is wrong, with valid false.
  const char* scan_number(const char* p, bool& valid);
  // INF, INFINITY or NAN, the last one also with (...)
  const char* scan_special(const char* p, bool& valid);

  // The error of a wrong character ends the line, or is the end of the file
  // if that cuts the value off. Others leave the unit after the last
  // character that was looked at (libgfortran).
  void bad_value(s::string_view what);
  void fail_here(s::string message);
  void fail_end() { fail(mIn->status()); }

  s::string mText;              // the value of a CHARACTER item
  s::string mNumber;
  // of the open line: the position, the end, and where the value starts
  const char* mAt = nullptr;
  const char* mEnd = nullptr;
  const char* mStart = nullptr;
  s::size_t mSize = 0;          // of the value
  s::int32_t mRepeat = 0;       // how many more items get it
  TY mType = TY::UNKNOWN;       // of it, UNKNOWN: a null value
  bool mOpen = false;           // a line is
  bool mLooked = false;         // the last one was peek(), not take()
  bool mAtNewline = false;      // take() passed the end of a line last
  bool mAtEnd = false;          // there are no more lines
  bool mComma = false;          // the last separator() had one
  bool mNullNext = false;       // the next item gets no value
  bool mComplete = false;       // a slash: no more items get one
  alignas(8) unsigned char mValue[16];  // of a number or LOGICAL item
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_LIST_INPUT_H
