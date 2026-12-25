#ifndef F77INTERPRET_INTERP_TEXT_UNIT_H
#define F77INTERPRET_INTERP_TEXT_UNIT_H

#include <cstdint>

#include <memory>
#include <string>

#include <alias.h>
#include <io_unit.h>
#include <record_reader.h>
#include <record_writer.h>

namespace f77i {

// Formatted records one after the other: lines (ADR-052). A WRITE after
// anything else ends the file there.
struct TextUnit final : IoUnit {
  // each_record: write out every record at once
  TextUnit(
      s::unique_ptr<ByteStream> stream,
      bool readable,
      bool writable,
      bool each_record = false,
      s::int64_t recl = NO_RECL)
    : IoUnit(s::move(stream), readable, writable, recl, true, false),
      mReader(*mStream, static_cast<s::size_t>(recl)),
      mWriter(*mStream, each_record, static_cast<s::size_t>(recl)) {}

  RecordReader* reader() override { return &mReader; }
  RecordWriter* writer() override { return &mWriter; }
  IoStatus take_status() override { return mWriter.take_status(); }
  void flush() override { mWriter.flush(); }
  IoStatus finish() override {
    mWriter.abandon();
    mWriter.flush();
    return mWriter.take_status();
  }
  // The first WRITE does not end the file, as one after a WRITE.
  void keep_rest() { mWrote = true; }
  // The next character of input, after the open record; -1 at the end.
  int get();
  // The next line, see UnitReader.
  bool next_line(s::string& line);
  int lines() { return mReader.lines(); }

protected:
  bool start_read(const Transfer& transfer, IoStatus& status) override;
  bool start_write(const Transfer& transfer, IoStatus& status) override;
  void stop_read(IoError error) override;
  // after an error the record stays open
  bool stop_write(bool failed) override;
  void drop_write() override {
    mWriter.abandon();
    mOpenRecord = false;
  }
  IoStatus move_to_start() override;
  IoStatus move_back() override;
  IoStatus end_file() override;
  IoStatus move_to_end() override;
  int get_byte() override;
  bool put_byte(char c) override;
  bool move_to(s::int64_t offset) override;
  s::int64_t offset() override;
  s::int64_t size() override;

private:
  enum class Mode : s::uint8_t { IDLE, READING, WRITING };

  // Leaves the stream where the unit is, for a stream that has offsets;
  // others stay as they are.
  IoStatus settle();
  // The reader takes the bytes from where the unit is.
  void start_reader();

  UnitReader mReader;
  UnitWriter mWriter;
  Mode mMode = Mode::IDLE;
  bool mList = false;           // the READ is list-directed
  bool mOpenRecord = false;     // the last WRITE left its record open
  bool mWrote = false;          // the last statement was a WRITE: the next one
                                // does not end the file, wherever FSEEK,
                                // FGETC or FPUTC moved the unit (libgfortran)
  bool mDropped = false;        // the record of the last WRITE is lost;
                                // BACKSPACE goes back over it
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_TEXT_UNIT_H
