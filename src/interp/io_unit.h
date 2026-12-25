#ifndef F77INTERPRET_INTERP_IO_UNIT_H
#define F77INTERPRET_INTERP_IO_UNIT_H

#include <cstddef>
#include <cstdint>

#include <memory>
#include <string>
#include <string_view>

#include <alias.h>
#include <byte_stream.h>
#include <io_error.h>
#include <record_reader.h>
#include <record_writer.h>

namespace f77i {

// The bytes of an unformatted record (ADR-053), those of one statement.
struct RawRecord {
  virtual ~RawRecord() = default;

  // The next size bytes of the record; false after an error, which status()
  // describes. What the record has before it ends is stored nevertheless.
  virtual bool read(char* to, s::size_t size) = 0;
  virtual bool write(const char* from, s::size_t size) = 0;
  // Ends the record that is read.
  virtual bool finish_read() = 0;
  const IoStatus& status() const { return mStatus; }

protected:
  bool fail(IoError error, s::string_view message) {
    return fail(IoStatus{s::string(message), error});
  }
  bool fail(IoStatus status) {
    mStatus = s::move(status);
    return false;
  }

private:
  IoStatus mStatus;
};

// The error of a statement whose unit is in use by another one.
IoStatus recursive_use();

// What a READ or WRITE says about its records.
struct Transfer {
  s::int64_t rec = 0;           // REC=
  bool has_rec = false;
  bool formatted = true;        // also list-directed
  bool list = false;            // list-directed
  const s::string* format_error = nullptr;      // the format is wrong
};

// A file, or a standard stream, connected to a unit (ADR-052, ADR-053). It
// is read or written at one position. The kinds of records are the
// subclasses.
struct IoUnit {
  // STATUS= of the OPEN, as far as another OPEN may ask for it again
  enum class Status : s::uint8_t { KNOWN, UNKNOWN, SCRATCH };
  // POSITION= of INQUIRE: that of the OPEN until the unit moves
  enum class Position : s::uint8_t { ASIS, REWIND, APPEND, MOVED };

  // What the offset of FSEEK counts from
  enum class Whence : s::uint8_t { START, POSITION, END };

  // RECL= if the OPEN has none; its low half is what INTEGER*4 shows, as in
  // libgfortran
  static constexpr s::int64_t NO_RECL = 0x7FFFFFFF7FFFFFFF;

  IoUnit(
      s::unique_ptr<ByteStream> stream,
      bool readable,
      bool writable,
      s::int64_t recl,
      bool formatted,
      bool direct)
    : mStream(s::move(stream)),
      mRecl(recl),
      mReadable(readable),
      mWritable(writable),
      mFormatted(formatted),
      mDirect(direct) {}
  IoUnit(const IoUnit&) = delete;
  IoUnit& operator=(const IoUnit&) = delete;
  virtual ~IoUnit() = default;

  bool is_formatted() const { return mFormatted; }
  bool is_direct() const { return mDirect; }

  // A READ or WRITE starts. Between a start that did not fail and the end
  // the unit is busy; status says why one did.
  bool begin_read(const Transfer& transfer, IoStatus& status);
  bool begin_write(const Transfer& transfer, IoStatus& status);
  void end_read(IoError error) {
    mBusy = false;
    // also in an empty file (libgfortran)
    if (error == IoError::END_OF_FILE) opened_at = Position::APPEND;
    stop_read(error);
  }
  // failed: the statement handles an error. False after an error of the
  // system, which take_status() gives.
  bool end_write(bool failed) {
    mBusy = false;
    return stop_write(failed);
  }
  // The statement that writes does not end: its record is lost.
  void cancel_write() {
    mBusy = false;
    drop_write();
  }
  virtual IoStatus take_status() = 0;

  // Where the records of the statement that runs are: raw() of an unformatted
  // unit, the others of a formatted one.
  virtual RecordReader* reader() { return nullptr; }
  virtual RecordWriter* writer() { return nullptr; }
  virtual RawRecord* raw() { return nullptr; }

  IoStatus rewind();
  IoStatus backspace();
  IoStatus endfile();
  // OPEN with POSITION='APPEND'
  IoStatus open_at_end();
  // Writes the records that have ended; the next statement reports an error.
  virtual void flush() = 0;
  // drops the record of a statement that did not end, and writes the others
  virtual IoStatus finish() = 0;
  IoStatus close();

  // Bytes at the position, whatever the records are (FGETC, FPUTC, FSEEK and
  // FTELL). The next READ or WRITE starts where they leave the unit, which is
  // not busy.
  // The next byte; -1 at the end, after an error and if the unit is not open
  // for reading.
  int read_character();
  bool write_character(char c);
  // False, and nothing moves, for an offset before the start of the file or
  // a unit that has no offsets.
  bool seek(s::int64_t offset, Whence whence);
  // The offset, negative if the unit has none.
  s::int64_t tell() { return mStream->offset() < 0 ? -1 : offset(); }
  // see ByteStream
  int descriptor() const { return mStream->descriptor(); }

  bool is_busy() const { return mBusy; }
  bool is_readable() const { return mReadable; }
  bool is_writable() const { return mWritable; }
  s::int64_t recl() const { return mRecl; }
  // the record after the last one read or written, 0 without direct access
  virtual s::int64_t next_record() const { return 0; }
  // POSITION= of INQUIRE
  Position position();

  s::string name;               // empty: a scratch file
  s::uint64_t device = 0;       // these two tell files apart
  s::uint64_t inode = 0;
  Status status = Status::UNKNOWN;
  Position opened_at = Position::ASIS;
  bool zeros = false;           // BLANK='ZERO'

protected:
  virtual bool start_read(const Transfer& transfer, IoStatus& status) = 0;
  virtual bool start_write(const Transfer& transfer, IoStatus& status) = 0;
  virtual void stop_read(IoError error) = 0;
  virtual bool stop_write(bool failed) = 0;
  virtual void drop_write() { static_cast<void>(stop_write(true)); }
  virtual IoStatus move_to_start() = 0;
  virtual IoStatus move_back() = 0;
  virtual IoStatus end_file() = 0;
  virtual IoStatus move_to_end() = 0;
  virtual int get_byte() = 0;
  virtual bool put_byte(char c) = 0;
  virtual bool move_to(s::int64_t offset) = 0;
  // The offset in the file, with what is buffered; negative if there is none.
  virtual s::int64_t offset() = 0;
  // the size of the file, with what is buffered
  virtual s::int64_t size() = 0;

  // Whether the statement is one that the unit takes.
  bool accepts(const Transfer& transfer, IoStatus& status) const {
    bool matches = transfer.formatted == mFormatted and
                   not transfer.has_rec and not mDirect;
    return matches or check(transfer, status);
  }
  bool check(const Transfer& transfer, IoStatus& status) const;

  s::unique_ptr<ByteStream> mStream;
  s::int64_t mRecl;

private:
  bool mReadable;
  bool mWritable;
  bool mFormatted;
  bool mDirect;
  bool mBusy = false;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_IO_UNIT_H
