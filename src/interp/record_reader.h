#ifndef F77INTERPRET_INTERP_RECORD_READER_H
#define F77INTERPRET_INTERP_RECORD_READER_H

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>

#include <alias.h>
#include <array_layout.h>
#include <byte_stream.h>
#include <io_error.h>

namespace f77i {

// Where input records come from (ADR-052): editing takes characters at the
// position in the open record, which may be past its end. The record is
// looked up when its first character is needed, so that an error of the
// format comes before the end of the file.
struct RecordReader {
  RecordReader() = default;
  RecordReader(const RecordReader&) = delete;
  RecordReader& operator=(const RecordReader&) = delete;
  virtual ~RecordReader() = default;

  // Whether there is a record to read; if not status() says why.
  bool ready() { return mReady or load(); }
  const IoStatus& status() const { return mStatus; }
  // whether a record was looked up and is not passed
  bool is_open() const { return mReady; }
  s::size_t position() const { return mPos; }
  // Whether the open record ends for good before the position: no field may
  // start there. Others have blanks after their end.
  bool is_over() const { return mReady and mFixed != 0 and mPos >= mFixed; }
  void move_to(s::size_t position) { mPos = position; }
  // Up to size characters from the position on, none after the content of
  // the record; it does not move.
  s::string_view peek(s::size_t size) const {
    s::size_t end = s::min(mLength, mContent);
    s::size_t at = s::min(mPos, end);
    return {mText + at, s::min(size, end - at)};
  }
  // Moves past a field of size characters. If the record ends within it the
  // position is that end, from which TL counts (libgfortran), but with a
  // content it is where the field ends, as F77 has it.
  void take(s::size_t size) {
    s::size_t end = s::max(mLength, mFixed);
    if (mContent == SIZE_MAX and mPos <= end and size > end - mPos) {
      mPos = end;
      mHitEnd = true;
    } else {
      mPos += size;
      mHitEnd = mHitEnd or mPos > end;
    }
  }
  // Opens the next record, or what is left of the open one, for
  // list-directed input: a line with all it has. status() says why there is
  // none.
  virtual bool open_line() { return ready(); }
  // Whether the open line ends with the file, without a newline.
  virtual bool ends_file() const { return false; }
  // Ends the open record, which must be ready.
  virtual void next_record() = 0;
  // '$': the next statement goes on in the last record.
  void keep_open() { mKeep = true; }
  bool is_kept() const { return mKeep; }
  // Whether a field went past the end of the open record.
  bool hit_end() const { return mHitEnd; }

protected:
  virtual bool load() = 0;
  bool fail(IoError error, s::string_view message) {
    mStatus = IoStatus{s::string(message), error};
    return false;
  }
  void start_record() {
    mPos = 0;
    mReady = mHitEnd = false;
  }

  const char* mText = nullptr;  // of the open record, if mReady
  s::size_t mLength = 0;
  s::size_t mPos = 0;
  s::size_t mContent = SIZE_MAX;        // where the text of fields ends
  s::size_t mFixed = 0;         // RECL=, if the record is as long: that of
                                // direct access always is, with blanks
  IoStatus mStatus;
  bool mReady = false;
  bool mHitEnd = false;
  bool mKeep = false;
};

// The records of a file, found in a buffer. A record ends at a newline, or a
// carriage return and a newline; the last one may end with the file. A
// carriage return alone ends the record for a field that reaches it, and the
// next one starts after it (libgfortran).
struct UnitReader final : RecordReader {
  // recl: characters of a record beyond them are not seen
  explicit UnitReader(ByteStream& in, s::size_t recl = SIZE_MAX)
    : mIn(in), mRecl(recl) {}

  // Reads from offset on, where the stream is; what the buffer has goes.
  void start(s::int64_t offset);
  // a statement starts, and goes on in a record that '$' or an error of the
  // format left open
  void begin() { mKeep = false; }
  // carriage returns and RECL= do not end it (libgfortran)
  bool open_line() override;
  bool ends_file() const override { return mNext == mLineEnd; }
  void next_record() override;
  // The statement ends within the record, and the next one goes on there.
  void leave();
  // The same, with what is left as a record of its own.
  void split();
  // What a line has beyond RECL= is the next record (libgfortran).
  void split_long() {
    mStart += mLength;
    start_record();
  }
  // The offset of the position in the file.
  s::int64_t offset() const {
    s::size_t in_record = mReady ? s::min(mPos, mLength) : 0;
    return mBase + static_cast<s::int64_t>(mStart + in_record);
  }
  // Moves to the start of the open record, or of the one before if nothing
  // of it is read; false if that is not in the buffer.
  bool backspace();
  // The next character after the open record, if there is one; -1 at the end.
  int get();
  // The same after what the statements before have read of an open record.
  int get_rest() {
    split();
    return get();
  }
  // For a session: the next whole line, without its newline; what was left
  // of the last one is passed. False at the end of the file, after which
  // there may be more (a terminal).
  bool next_line(s::string& line);
  // the lines passed so far, counted since next_line() was called first, also
  // one that was read in part
  int lines() {
    count_lines();
    return mLines + (mReady or mInLine ? 1 : 0);
  }

  // the file is positioned after its end
  bool is_past_end() const { return mPastEnd; }
  void set_past_end(bool past) { mPastEnd = past; }

private:
  struct Free {
    void operator()(char* p) const { s::free(p); }
  };

  static constexpr s::size_t BUFFER_SIZE = 1 << 16;
  // what the first read after a move takes: BACKSPACE and READ in turn need
  // no more
  static constexpr s::size_t FIRST_READ = 1 << 12;
  // most bytes of a record
  static constexpr s::size_t MAX_RECORD = INT32_MAX;

  bool load() override;
  // Finds the end of the line at mStart, and reads as far, unless it is known.
  bool find_line();
  // Appends bytes to the buffer, which keeps those from mStart on: how many,
  // 0 at the end of the file, negative after an error.
  s::int64_t fill();
  // counts the lines before mStart
  void count_lines();

  ByteStream& mIn;
  s::unique_ptr<char, Free> mData;
  s::size_t mCapacity = 0;
  s::size_t mFilled = 0;
  // indexes into the buffer: the open record, and what follows it if mReady
  s::size_t mStart = 0;
  s::size_t mNext = 0;
  s::size_t mLineEnd = 0;       // where the line of a cut record ends
  s::int64_t mBase = 0;         // offset of the buffer in the file
  s::size_t mRead = FIRST_READ; // most bytes of the next read
  s::size_t mRecl;
  s::size_t mCounted = 0;       // index into the buffer
  int mLines = 0;
  bool mCounts = false;         // next_line() is in use
  bool mInLine = false;         // no newline is before what is counted
  bool mFound = false;          // the line at mStart, or what is left of it,
                                // ends at mLineEnd
  bool mCut = false;            // the record ends at a carriage return, or
                                // the last one did and its line goes on
  bool mPastEnd = false;
};

// The records of an internal file. Reading past a file of one record that is
// no array gives blank ones (libgfortran).
struct InternalReader final : RecordReader {
  // content: where the last blanks start, which fields do not see; without
  // it they do. places: where the records are if there are gaps between them.
  void open(
      const char* data,
      s::size_t size,
      s::uint64_t count,
      bool array,
      s::size_t content = SIZE_MAX,
      const ElementPlaces& places = {})
  {
    start_record();
    mKeep = false;
    mText = data;
    mSize = size;
    mContent = content;
    mLeft = mCount = count;
    mArray = array;
    mPlaces = places;
  }
  // a variable has one record here, too
  bool open_line() override;
  void next_record() override {
    start_record();
    if (mLeft == 0) return;
    --mLeft;
    if (mPlaces.dims == nullptr) mText += mSize;
    else if (mLeft != 0)
      mText = reinterpret_cast<const char*>(
          static_cast<s::uintptr_t>(mPlaces.at(mCount - mLeft)));
  }

private:
  bool load() override;
  bool fail_end() {
    return fail(IoError::END_OF_FILE,
                "the input has more records than the internal file");
  }

  ElementPlaces mPlaces;
  s::uint64_t mCount = 0;       // of all records
  s::size_t mSize = 0;          // of a record
  s::uint64_t mLeft = 0;        // records from the open one on
  bool mArray = false;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_RECORD_READER_H
