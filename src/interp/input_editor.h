#ifndef F77INTERPRET_INTERP_INPUT_EDITOR_H
#define F77INTERPRET_INTERP_INPUT_EDITOR_H

#include <cstddef>

#include <algorithm>
#include <string>
#include <string_view>

#include <alias.h>
#include <fun_type.h>
#include <io_error.h>
#include <record_reader.h>

namespace f77i {

inline char upper(char c) {
  return c >= 'a' and c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
}

// Whether text starts with word, which is in upper case.
inline bool starts_with_word(s::string_view text, s::string_view word) {
  return text.size() >= word.size() and
         s::equal(word.begin(), word.end(), text.begin(),
                  [](char a, char b) { return a == upper(b); });
}

// Turns characters of records into the items of one input statement.
struct InputEditor : IoEditor {
  static constexpr s::string_view LIST = "input list";

  // Stores the next value in the variable of size bytes at to. A null value
  // changes nothing, and neither does an item after an error.
  virtual void item(TY type, s::size_t size, unsigned char* to) = 0;
  // Ends the statement: it reads a record even without items.
  virtual void finish() {
    if (failed() or mIn->is_kept()) return;
    if (mIn->ready()) mIn->next_record();
    else fail(mIn->status());
  }

protected:
  void start(RecordReader& in) {
    mIn = &in;
    clear_error();
  }

  void bad_value(s::string_view text, s::string_view what) {
    s::string shown(text.substr(0, MAX_SHOWN));
    if (text.size() > MAX_SHOWN) shown += "...";
    fail(IoError::READ_VALUE, "'" + shown + "' is not " + s::string(what));
  }

  // as much of a wrong value as a message shows
  static constexpr s::size_t MAX_SHOWN = 40;

  RecordReader* mIn = nullptr;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_INPUT_EDITOR_H
