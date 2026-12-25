#ifndef F77INTERPRET_INTERP_INPUT_EDITOR_H
#define F77INTERPRET_INTERP_INPUT_EDITOR_H

#include <cstddef>

#include <string_view>

#include <alias.h>
#include <fun_type.h>
#include <io_error.h>
#include <record_reader.h>

namespace f77i {

// Turns characters of records into the items of one input statement.
struct InputEditor : IoEditor {
  static constexpr s::string_view LIST = "input list";

  // Stores the next value in the variable of size bytes at to. After an
  // error it keeps its value.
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

  RecordReader* mIn = nullptr;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_INPUT_EDITOR_H
