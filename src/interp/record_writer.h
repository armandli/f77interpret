#ifndef F77INTERPRET_INTERP_RECORD_WRITER_H
#define F77INTERPRET_INTERP_RECORD_WRITER_H

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include <memory>
#include <string_view>
#include <utility>

#include <alias.h>
#include <array_layout.h>
#include <byte_stream.h>
#include <io_error.h>

namespace f77i {

// Where output records go (ADR-051): editing puts characters at the position
// in the open record, a subclass knows where its memory is and what the end
// of a record means.
struct RecordWriter {
  RecordWriter() = default;
  RecordWriter(const RecordWriter&) = delete;
  RecordWriter& operator=(const RecordWriter&) = delete;
  virtual ~RecordWriter() = default;

  // The place of size bytes at the position, which moves past them; nullptr
  // if the record has no room for them.
  char* take(s::size_t size) {
    if (size > static_cast<s::size_t>(mLimit - mPos) and not make_room(size))
      return nullptr;
    char* place = mPos;
    mPos += size;
    return place;
  }
  s::size_t position() const {
    return static_cast<s::size_t>(mPos - mStart);
  }
  // the position after the farthest character
  s::size_t length() const { return static_cast<s::size_t>(end() - mStart); }
  // Moves to position: blanks fill what is past the farthest character.
  // False if the record has no room.
  bool move_to(s::size_t position);
  // blanks over the size characters before the position
  void blank(s::size_t size) { s::memset(mPos - size, ' ', size); }
  // Ends the open record and starts the next one; false if there is none.
  virtual bool next_record() = 0;
  // ends the last record of a statement
  virtual void end_statement() = 0;
  // '$': no record of the statement ends from here on; the next statement
  // continues the last one at its position. Internal files ignore it.
  virtual void keep_open() {}
  // Whether size bytes have no place because there is no record, although
  // one would have room for them.
  virtual bool lacks_record(s::size_t) const { return false; }

protected:
  // enlarges the memory of the record; the pointers may change
  virtual bool make_room(s::size_t size) = 0;
  // past the farthest character
  char* end() const { return mPos > mEnd ? mPos : mEnd; }

  char* mPos = nullptr;
  char* mLimit = nullptr;       // of the memory
  char* mStart = nullptr;       // of the open record
  char* mEnd = nullptr;         // the farthest position before the last move
                                // to the left
};

// The records of a file: they collect in a buffer that flush() writes out.
// After an error of the system everything up to take_status() is dropped.
struct UnitWriter final : RecordWriter {
  // each_record: flush after every record (a terminal)
  // recl: most characters of a record
  explicit UnitWriter(
      ByteStream& out,
      bool each_record = false,
      s::size_t recl = SIZE_MAX)
    : mOut(out), mRecl(recl), mEachRecord(each_record) {}

  // A statement starts; it goes on in the record that one before it left
  // open. stream: it never moves to the left, so that parts of a long record
  // may be written before its end.
  void open(bool stream);
  // '$' was used
  bool is_kept() const { return mOpenEnd; }
  // whether abandon() leaves nothing of the open record
  bool can_drop() const { return length() != 0 and not mPartial; }
  void keep_open() override { mOpenEnd = true; }
  bool next_record() override;
  void end_statement() override;
  // c goes to the position, and no record ends; false after an error
  bool put_character(char c);
  // drops the open record; the line ends if a part of it is written
  void abandon();
  // writes the records that have ended
  void flush() { write(static_cast<s::size_t>(mStart - mData.get())); }
  // the bytes that are not written yet
  s::size_t buffered() const {
    return static_cast<s::size_t>(end() - mData.get());
  }
  bool failed() const { return mStatus.failed(); }
  // the first error of a write since the last call
  IoStatus take_status() {
    if (not mStatus.failed()) return {};
    return s::exchange(mStatus, IoStatus{});
  }

private:
  struct Free {
    void operator()(char* p) const { s::free(p); }
  };

  // bytes kept before a write
  static constexpr s::size_t BUFFER_SIZE = 1 << 16;
  // most bytes of a record
  static constexpr s::size_t MAX_RECORD = INT32_MAX;

  bool make_room(s::size_t size) override;
  // takes the first count bytes out of the buffer and writes them
  void write(s::size_t count);
  // Writes text. After an error the file ends before the first line that is
  // not whole, but only if it ends where this wrote last: others may write
  // to it too.
  void put(s::string_view text);
  // ends the memory of the record where RECL= ends it
  void set_limit() {
    s::size_t left = mRecl - mGone;
    mLimit = static_cast<s::size_t>(mBufferEnd - mStart) > left
        ? mStart + left : mBufferEnd;
  }

  ByteStream& mOut;
  s::unique_ptr<char, Free> mData;
  IoStatus mStatus;
  char* mBufferEnd = nullptr;
  s::size_t mRecl;
  s::int64_t mAt = -1;          // where the last write ended in the file
  s::int64_t mLine = -1;        // start of the line there that did not end
  s::size_t mGone = 0;          // bytes of the open record that are written
  bool mEachRecord;
  bool mStream = false;
  bool mOpenEnd = false;
  bool mPartial = false;        // some of the open record is written
};

// The records of an internal file: a CHARACTER variable, or the elements of
// an array, written in place. Used again for each statement.
struct InternalWriter final : RecordWriter {
  // count records of size bytes from data on; none if the array is empty.
  // Those of a section with gaps between them are at places.
  void open(
      char* data,
      s::size_t size,
      s::uint64_t count,
      const ElementPlaces& places = {})
  {
    mPlaces = places;
    mSize = size;
    mLeft = mCount = count;
    start(data, count == 0 ? 0 : size);
  }
  bool next_record() override;
  void end_statement() override;
  bool lacks_record(s::size_t size) const override {
    return mLeft == 0 and size <= mSize;
  }

private:
  bool make_room(s::size_t) override { return false; }
  void start(char* record, s::size_t size) {
    mPos = mStart = mEnd = record;
    mLimit = record + size;
  }

  ElementPlaces mPlaces;
  s::uint64_t mCount = 0;       // of all records
  s::size_t mSize = 0;          // of a record
  s::uint64_t mLeft = 0;        // records from the open one on
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_RECORD_WRITER_H
