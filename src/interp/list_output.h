#ifndef F77INTERPRET_INTERP_LIST_OUTPUT_H
#define F77INTERPRET_INTERP_LIST_OUTPUT_H

#include <cstddef>
#include <cstdint>

#include <ostream>
#include <string>
#include <string_view>

#include <alias.h>
#include <arith.h>

namespace f77i {

// List-directed output records with the bytes gfortran writes (ADR-047):
// every item takes a fixed width by its type after one blank, but a
// character item that follows another has no blank before it. Records are
// not broken into lines (gfortran's default record length is 1 GiB).
// Records collect in a buffer that flush() writes out.
struct ListOutput {
  // each_record: flush after every record (a terminal)
  explicit ListOutput(s::ostream& out, bool each_record = false)
    : mOut(out), mEachRecord(each_record) {}

  void begin() {
    mRecord = mBuffer.size();
    mPartial = false;
    mAfterText = false;
    mOpen = true;
  }
  void end();
  bool is_open() const { return mOpen; }
  // drops the record that a run-time error or STOP interrupts (gfortran);
  // the line ends if a part of a long record is already written
  void abandon() {
    if (not mOpen) return;
    mBuffer.resize(mRecord);
    if (mPartial) mBuffer += '\n';
    mPartial = false;
    mOpen = false;
  }
  // writes the buffer, an open record as far as it is there
  void flush() { write(mBuffer.size()); }
  // writes the records that have ended
  void flush_records() { write(mOpen ? mRecord : mBuffer.size()); }

  void integer(s::int64_t value, s::size_t size);
  void logical(bool value) { item(value ? "T" : "F", 1); }
  void real(float value);
  void real(double value);
  void complex(Complex<float> value);
  void complex(Complex<double> value);
  void text(s::string_view value);

protected:
  // bytes kept before a write
  static constexpr s::size_t BUFFER_SIZE = 1 << 16;

  // writes the first count bytes of the buffer
  void write(s::size_t count);
  // writes a part of a long record
  void flush_partial() {
    if (mBuffer.size() >= BUFFER_SIZE) flush();
  }
  void item(s::string_view value, s::size_t width);

private:
  s::ostream& mOut;
  s::string mBuffer;
  s::size_t mRecord = 0;     // start of the open record in mBuffer
  bool mOpen = false;
  bool mPartial = false;     // some of the open record is written
  bool mAfterText = false;   // the record's last item was a character item
  bool mEachRecord;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_LIST_OUTPUT_H
