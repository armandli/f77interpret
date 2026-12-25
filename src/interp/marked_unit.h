#ifndef F77INTERPRET_INTERP_MARKED_UNIT_H
#define F77INTERPRET_INTERP_MARKED_UNIT_H

#include <cstddef>
#include <cstdint>

#include <memory>

#include <alias.h>
#include <file_buffer.h>
#include <io_unit.h>

namespace f77i {

// Unformatted records one after the other, in the files of gfortran
// (ADR-053): the length of a record is before and after its bytes, in four
// bytes each. A long record is in parts, each with its markers; the one
// before a part is negative if another part follows, the one after it if one
// came before. A WRITE ends the file after its record.
struct MarkedUnit final : IoUnit, RawRecord {
  // most bytes of a part (libgfortran)
  static constexpr s::int64_t MAX_PART = 2147483639;

  // part: MAX_PART, less only in tests
  MarkedUnit(
      s::unique_ptr<ByteStream> stream,
      bool readable,
      bool writable,
      s::int64_t recl = NO_RECL,
      s::int64_t part = MAX_PART)
    : IoUnit(s::move(stream), readable, writable, recl, false, false),
      mBuffer(*mStream),
      mMaxPart(part) {}

  // an ENDFILE connected the unit: it is after an endfile record, although it
  // is at the start of its file (libgfortran)
  void set_past_end() { mPastEnd = true; }

  RawRecord* raw() override { return this; }
  IoStatus take_status() override;
  void flush() override;
  IoStatus finish() override;

  bool read(char* to, s::size_t size) override;
  bool write(const char* from, s::size_t size) override;
  bool finish_read() override;

protected:
  bool start_read(const Transfer& transfer, IoStatus& status) override;
  bool start_write(const Transfer& transfer, IoStatus& status) override;
  void stop_read(IoError error) override;
  // after an error the file ends before the record
  bool stop_write(bool failed) override;
  IoStatus move_to_start() override;
  IoStatus move_back() override;
  IoStatus end_file() override;
  IoStatus move_to_end() override;
  int get_byte() override;
  bool put_byte(char c) override;
  bool move_to(s::int64_t offset) override;
  s::int64_t offset() override { return mPos; }
  s::int64_t size() override { return mBuffer.size(); }

private:
  static constexpr s::int64_t MARKER = 4;

  // The marker at offset: how many of its bytes there are, negative after an
  // error.
  s::int64_t read_marker(s::int64_t offset, s::int32_t& value);
  // Goes on with the next part of the record; false after an error.
  bool next_part();
  void open_part(s::int32_t marker);
  bool fail_corrupt();
  bool fail_buffer() { return fail(take_status()); }

  // The unit moved to a place where no record needs to start.
  void leave_records();

  void start_part();
  void end_part(bool more);

  FileBuffer mBuffer;
  s::int64_t mMaxPart;
  s::int64_t mPos = 0;          // in the file; between statements at the start
                                // of a record
  s::int64_t mLeft = 0;         // bytes of the part that are not read
  s::int64_t mRoom = 0;         // those of the record until RECL= ends it
  s::int64_t mRecord = 0;       // start of the last record
  s::int64_t mPart = 0;         // and of its part
  s::int64_t mWritten = 0;      // of a record before which the file has all
  bool mMore = false;           // read: another part follows
  bool mLater = false;          // written: the part is not the first
  bool mAtEnd = false;          // the file is known to end at mPos
  bool mDropped = false;        // the last WRITE failed; BACKSPACE goes back
                                // over its record, which is gone
  bool mPastEnd = false;        // the endfile record is passed
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_MARKED_UNIT_H
