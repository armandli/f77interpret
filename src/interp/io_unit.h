#ifndef F77INTERPRET_INTERP_IO_UNIT_H
#define F77INTERPRET_INTERP_IO_UNIT_H

#include <cstdint>

#include <istream>
#include <memory>
#include <ostream>
#include <string>
#include <string_view>

#include <alias.h>
#include <byte_stream.h>
#include <io_error.h>
#include <record_reader.h>
#include <record_writer.h>

namespace f77i {

// The specifiers of OPEN and CLOSE that are texts
enum class SP : s::uint32_t {
  FILE, STATUS, ACCESS, FORM, BLANK, ACTION, POSITION,
};

// Those one statement has.
struct UnitSpecs {
  void set(SP kind, s::string_view text) {
    values[static_cast<s::uint32_t>(kind)] = text;
    given |= 1u << static_cast<s::uint32_t>(kind);
  }
  bool has(SP kind) const {
    return (given >> static_cast<s::uint32_t>(kind) & 1) != 0;
  }
  s::string_view operator[](SP kind) const {
    return values[static_cast<s::uint32_t>(kind)];
  }

  s::string_view values[7];
  s::uint32_t given = 0;
};

// A file, or a standard stream, connected to a unit (ADR-052). It is read or
// written at one position; a WRITE after anything else ends the file there.
struct IoUnit {
  // STATUS= of the OPEN, as far as another OPEN may ask for it again
  enum class Status : s::uint8_t { KNOWN, UNKNOWN, SCRATCH };

  IoUnit(
      s::unique_ptr<ByteStream> stream,
      bool readable,
      bool writable,
      bool each_record = false)
    : mStream(s::move(stream)),
      mReader(*mStream),
      mWriter(*mStream, each_record),
      mReadable(readable),
      mWritable(writable) {}

  // A READ or WRITE starts; stream as for UnitWriter. Between a start that
  // did not fail and the end the unit is busy; status says why one did.
  bool begin_read(IoStatus& status);
  bool begin_write(bool stream, IoStatus& status);
  void end_read(IoError error);
  // failed: the statement handles an error, and its record stays open. False
  // after an error of the system, which take_status() gives.
  bool end_write(bool failed);
  IoStatus take_status() { return mWriter.take_status(); }

  IoStatus rewind();
  IoStatus backspace();
  IoStatus endfile();
  // past: the unit is after the endfile record.
  IoStatus seek_end(bool past = false);
  // Writes the records that have ended; the next statement reports an error.
  void flush() { mWriter.flush(); }
  // drops the record of a statement that did not end, and writes the others
  IoStatus finish() {
    mWriter.abandon();
    mWriter.flush();
    return mWriter.take_status();
  }
  IoStatus close();
  // The next character of input, after the open record; -1 at the end.
  int get();

  RecordReader& reader() { return mReader; }
  RecordWriter& writer() { return mWriter; }
  bool is_busy() const { return mBusy; }
  bool is_readable() const { return mReadable; }
  bool is_writable() const { return mWritable; }

  s::string name;               // empty: a standard stream or scratch file
  s::uint64_t device = 0;       // these two tell files apart
  s::uint64_t inode = 0;
  Status status = Status::UNKNOWN;
  bool zeros = false;           // BLANK='ZERO'

private:
  enum class Mode : s::uint8_t { IDLE, READING, WRITING };

  // Leaves the stream where the unit is, for a stream that has offsets;
  // others stay as they are.
  IoStatus settle();

  s::unique_ptr<ByteStream> mStream;
  UnitReader mReader;
  UnitWriter mWriter;
  Mode mMode = Mode::IDLE;
  bool mReadable;
  bool mWritable;
  bool mBusy = false;
  bool mOpenRecord = false;     // the last WRITE left its record open
};

// What the values of an OPEN's specifiers are (io_unit.cpp).
struct OpenModes;

// The units by number. 0, 5 and 6 are connected when the program starts; the
// others, and these once they are closed, are fort.N in the current directory
// until an OPEN says otherwise.
struct UnitTable {
  // flush_records: out is a terminal
  UnitTable(
      s::istream& in,
      s::ostream& out,
      s::ostream& err,
      bool flush_records);

  // The unit for a READ or WRITE, connected now if it is not; nullptr if
  // that fails, for the reason in status.
  IoUnit* connect(s::int64_t number, IoStatus& status) {
    IoUnit* unit = find(number);
    return unit != nullptr ? unit : connect_new(number, status);
  }
  IoStatus open(s::int64_t number, const UnitSpecs& specs);
  IoStatus close(s::int64_t number, const UnitSpecs& specs);
  IoStatus rewind(s::int64_t number);
  IoStatus backspace(s::int64_t number);
  IoStatus endfile(s::int64_t number);
  // Writes what the unit has buffered, all units for a negative number.
  void flush(s::int64_t number);
  // The program ends: writes and closes all units. The first error of this
  // call and those before it.
  const IoStatus& finish();
  // The next character of standard input, whatever unit 5 is now.
  int input_character() { return mInput->get(); }

private:
  // nullptr if it is not connected
  IoUnit* find(s::int64_t number) {
    if (mLast != nullptr and mLastNumber == number) return mLast;
    auto it = mUnits.find(number);
    if (it == mUnits.end()) return nullptr;
    mLastNumber = number;
    return mLast = it->second.get();
  }
  IoUnit* connect_new(s::int64_t number, IoStatus& status);
  // The new unit replaces none.
  IoStatus open_file(
      s::int64_t number,
      const UnitSpecs& specs,
      const OpenModes& modes);
  // an OPEN of the file the unit is connected to
  IoStatus reopen(IoUnit& unit, const OpenModes& modes);
  // Closes and forgets the unit.
  IoStatus disconnect(s::int64_t number);

  umap<s::int64_t, s::shared_ptr<IoUnit>> mUnits;
  s::shared_ptr<IoUnit> mInput;       // standard input, for PAUSE
  IoStatus mFailure;
  IoUnit* mLast = nullptr;            // the last one found
  s::int64_t mLastNumber = 0;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_IO_UNIT_H
