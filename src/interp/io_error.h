#ifndef F77INTERPRET_INTERP_IO_ERROR_H
#define F77INTERPRET_INTERP_IO_ERROR_H

#include <string>
#include <utility>

#include <alias.h>

namespace f77i {

// IOSTAT= values, those of libgfortran. The errors of the operating system
// are their errno values.
enum class IoError : int {
  NONE = 0,
  END_OF_FILE = -1,     // also: no more records in an internal file
  END_OF_RECORD = -2,
  OPTION_CONFLICT = 5001,       // a statement that the unit does not take
  BAD_OPTION = 5002,
  MISSING_OPTION = 5003,        // RECL= or REC=
  BAD_UNIT = 5005,
  FORMAT = 5006,
  BAD_ACTION = 5007,    // READ of a file open for writing, or the reverse
  AFTER_END = 5008,     // READ after the endfile record
  BAD_MARKER = 5009,    // a part of a record marker at the end of the file
  READ_VALUE = 5010,
  READ_OVERFLOW = 5011,
  RECORD_FULL = 5015,   // WRITE of more than RECL= with direct access
  SHORT_RECORD = 5016,  // READ of more than the record has
  CORRUPT_FILE = 5017,  // the file ends within a record
  RECURSIVE = 5021,
};

constexpr bool is_system_error(IoError error) {
  return error > IoError::NONE and error < IoError::OPTION_CONFLICT;
}

// What became of an operation on a unit; message only after an error.
struct IoStatus {
  bool failed() const { return error != IoError::NONE; }

  s::string message;
  IoError error = IoError::NONE;
};

// The error errno names, in doing what.
IoStatus system_error(s::string_view what);

// The first error of an I/O statement ends it: items after it change
// nothing.
struct IoEditor {
  virtual ~IoEditor() = default;

  bool failed() const { return mStatus.failed(); }
  IoError error() const { return mStatus.error; }
  const s::string& message() const { return mStatus.message; }
  void fail(IoError error, s::string message) {
    fail(IoStatus{s::move(message), error});
  }
  void fail(IoStatus status) {
    if (not failed()) mStatus = s::move(status);
  }

protected:
  void clear_error() { mStatus.error = IoError::NONE; }

private:
  IoStatus mStatus;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_IO_ERROR_H
