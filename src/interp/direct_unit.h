#ifndef F77INTERPRET_INTERP_DIRECT_UNIT_H
#define F77INTERPRET_INTERP_DIRECT_UNIT_H

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include <memory>

#include <alias.h>
#include <file_buffer.h>
#include <io_unit.h>
#include <record_reader.h>
#include <record_writer.h>

namespace f77i {

// Records of RECL= bytes each, by number (ADR-053): record N starts at byte
// (N - 1) * RECL, nothing is between them. What a WRITE leaves of a record is
// blank, or zero bytes if it is unformatted.
struct DirectUnit final : IoUnit {
  DirectUnit(
      s::unique_ptr<ByteStream> stream,
      bool readable,
      bool writable,
      s::int64_t recl,
      bool formatted)
    : IoUnit(s::move(stream), readable, writable, recl, formatted, true),
      mBuffer(*mStream),
      mReader(*this),
      mWriter(*this),
      mRaw(*this) {}

  RecordReader* reader() override { return &mReader; }
  RecordWriter* writer() override { return &mWriter; }
  RawRecord* raw() override { return &mRaw; }
  s::int64_t next_record() const override { return mNext; }
  IoStatus take_status() override { return mBuffer.take_status(); }
  // a program's FLUSH also asks for what others have written since
  void flush() override { mBuffer.restart(0); }
  IoStatus finish() override {
    mBuffer.flush();
    return mBuffer.take_status();
  }

protected:
  bool start_read(const Transfer& transfer, IoStatus& status) override;
  bool start_write(const Transfer& transfer, IoStatus& status) override;
  void stop_read(IoError error) override;
  // after an error a formatted record is as it was before
  bool stop_write(bool failed) override;
  IoStatus move_to_start() override {
    return {"REWIND of a unit that is open for direct access",
            IoError::BAD_OPTION};
  }
  IoStatus move_back() override {
    return {"BACKSPACE of a unit that is open for direct access",
            IoError::OPTION_CONFLICT};
  }
  IoStatus end_file() override {
    return {"ENDFILE on a unit that is open for direct access",
            IoError::OPTION_CONFLICT};
  }
  IoStatus move_to_end() override { return {}; }
  int get_byte() override;
  bool put_byte(char c) override;
  bool move_to(s::int64_t offset) override {
    mOffset = offset;
    return true;
  }
  s::int64_t offset() override { return mOffset; }
  s::int64_t size() override { return mBuffer.size(); }

private:
  struct Free {
    void operator()(char* p) const { s::free(p); }
  };

  // Formatted records, read when their first character is needed.
  struct Reader final : RecordReader {
    explicit Reader(DirectUnit& unit) : mUnit(unit) {
      mFixed = static_cast<s::size_t>(unit.recl());
    }

    void begin() {
      mKeep = false;
      start_record();
    }
    void next_record() override {
      mUnit.pass_record();
      start_record();
    }

  protected:
    bool load() override;

  private:
    DirectUnit& mUnit;
    s::unique_ptr<char, Free> mData;
    s::size_t mCapacity = 0;
  };

  struct Writer final : RecordWriter {
    explicit Writer(DirectUnit& unit) : mUnit(unit) {}

    void begin();
    bool next_record() override;
    void end_statement() override { next_record(); }
    void keep_open() override { mOpenEnd = true; }

  private:
    bool make_room(s::size_t size) override;

    DirectUnit& mUnit;
    s::unique_ptr<char, Free> mData;
    bool mOpenEnd = false;      // '$' was used
  };

  struct Raw final : RawRecord {
    explicit Raw(DirectUnit& unit) : mUnit(unit) {}

    bool read(char* to, s::size_t size) override;
    bool write(const char* from, s::size_t size) override;
    bool finish_read() override {
      mUnit.pass_record();
      return true;
    }

  private:
    DirectUnit& mUnit;
  };

  // Moves to record rec if there can be one.
  bool find_record(s::int64_t rec, IoStatus& status);
  s::int64_t record_offset() const { return (mRecord - 1) * mRecl; }
  // The record is read or written, and the next one follows.
  void pass_record() {
    mNext = ++mRecord;
    mDone = 0;
    mOffset = record_offset();
  }

  FileBuffer mBuffer;
  Reader mReader;
  Writer mWriter;
  Raw mRaw;
  s::int64_t mRecord = 1;       // the one that is read or written
  s::int64_t mDone = 0;         // unformatted: bytes of it so far
  s::int64_t mNext = 1;         // NEXTREC= of INQUIRE
  s::int64_t mOffset = 0;       // of FTELL and FGETC: after the last record
                                // until they move it
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_DIRECT_UNIT_H
