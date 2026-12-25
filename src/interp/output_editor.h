#ifndef F77INTERPRET_INTERP_OUTPUT_EDITOR_H
#define F77INTERPRET_INTERP_OUTPUT_EDITOR_H

#include <cstddef>
#include <cstdint>

#include <string_view>

#include <alias.h>
#include <arith.h>
#include <io_error.h>
#include <record_writer.h>

namespace f77i {

// Turns the items of one output statement into characters of its records.
struct OutputEditor : IoEditor {
  static constexpr s::string_view LIST = "output list";

  // size is that of the item's kind
  virtual void integer(s::int64_t value, s::size_t size) = 0;
  virtual void logical(bool value, s::size_t size) = 0;
  virtual void real(float value) = 0;
  virtual void real(double value) = 0;
  virtual void complex(Complex<float> value) = 0;
  virtual void complex(Complex<double> value) = 0;
  virtual void text(s::string_view value) = 0;

  void fail_file() {
    fail(IoError::END_OF_FILE, "the output has more records than the "
         "internal file");
  }

protected:
  void start(RecordWriter& out) {
    mOut = &out;
    clear_error();
  }
  // The place of the next size characters; after an error nullptr. more
  // characters belong to the same item.
  char* take(s::size_t size, s::size_t more = 0) {
    char* place = failed() ? nullptr : mOut->take(size);
    if (place == nullptr) fail_record(size + more);
    return place;
  }
  // size bytes, from the position or the start of the record, have no place
  void fail_record(s::size_t size) {
    if (mOut->lacks_record(size)) return fail_file();
    fail(IoError::END_OF_RECORD, "the output does not fit in the record");
  }

  RecordWriter* mOut = nullptr;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_OUTPUT_EDITOR_H
