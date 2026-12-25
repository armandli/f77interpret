#ifndef F77INTERPRET_INTERP_FILE_BUFFER_H
#define F77INTERPRET_INTERP_FILE_BUFFER_H

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <memory>
#include <utility>

#include <alias.h>
#include <byte_stream.h>
#include <io_error.h>

namespace f77i {

// The bytes of a file at any offset, through one window of it that is kept in
// memory (ADR-053). Large pieces do not go through the window. A pipe is read
// and written forward only, its offsets count from the first byte.
struct FileBuffer final {
  static constexpr s::size_t CAPACITY = 1 << 16;

  explicit FileBuffer(ByteStream& stream)
    : mStream(stream),
      mSeekable(stream.offset() >= 0) {}

  // The bytes read, fewer than size only at the end of the file; negative
  // after an error, which take_status() gives.
  s::int64_t read(s::int64_t offset, char* to, s::size_t size);
  // An error is kept for take_status(); what was not written is lost.
  void write(s::int64_t offset, const char* from, s::size_t size);
  // The same for a few bytes before the window, which stays.
  void patch(s::int64_t offset, const char* from, s::size_t size);
  // Writes count times c.
  void fill(s::int64_t offset, char c, s::int64_t count);
  void flush();
  // Flushes, and forgets what the window has; the next one starts at offset.
  void restart(s::int64_t offset) {
    flush();
    drop_window(offset);
  }
  // Ends the file at offset.
  void truncate(s::int64_t offset) {
    cut_window(offset);
    cut_file(offset);
  }
  // Takes back what write() gave after offset. The file ends there if it ends
  // where this wrote last: others may write to it too.
  void take_back(s::int64_t offset) {
    cut_window(offset);
    if (mStream.size() == mWritten) cut_file(offset);
  }
  // the size of the file, with what is not written yet
  s::int64_t size() const {
    s::int64_t written = mStream.size();
    if (mDirtyEnd == 0) return written;
    return s::max(written, mBase + static_cast<s::int64_t>(mDirtyEnd));
  }

  bool is_seekable() const { return mSeekable; }
  bool failed() const { return mStatus.failed(); }
  // The first byte that is not written yet; INT64_MAX if all are.
  s::int64_t unwritten() const {
    return mDirtyEnd == 0 ? INT64_MAX
                          : mBase + static_cast<s::int64_t>(mDirtyStart);
  }
  // Where the first bytes are that could not be written since the last
  // take_status(); INT64_MAX if there are none.
  s::int64_t lost() const { return mLost; }
  // the first error since the last call
  IoStatus take_status() {
    if (not failed()) return {};
    mLost = INT64_MAX;
    return s::exchange(mStatus, IoStatus{});
  }

private:
  // what the first read after a move takes; reads that go on take more
  static constexpr s::size_t FIRST_READ = 1 << 12;

  bool holds(s::int64_t offset) const {
    return offset >= mBase and
           offset - mBase < static_cast<s::int64_t>(mFilled);
  }
  void fail(s::string_view what) {
    if (not failed()) mStatus = system_error(what);
  }
  // Moves the stream; it is where the last read or write left it.
  bool move_to(s::int64_t offset);
  // Reads the window that has the size bytes at offset, as far as the file
  // has them; false after an error.
  bool load(s::int64_t offset, s::size_t size);
  void write_through(s::int64_t offset, const char* from, s::size_t size);
  // drops what the window has after offset, and writes the rest
  void cut_window(s::int64_t offset);
  void cut_file(s::int64_t offset);
  void drop_window(s::int64_t base) {
    mBase = base;
    mFilled = mDirtyStart = mDirtyEnd = 0;
  }
  void need_memory() {
    if (mData == nullptr)
      mData = s::make_unique_for_overwrite<char[]>(CAPACITY);
  }

  ByteStream& mStream;
  s::unique_ptr<char[]> mData;
  IoStatus mStatus;
  s::int64_t mAt = -1;          // where the stream is; -1: unknown
  s::int64_t mLost = INT64_MAX;
  s::int64_t mWritten = 0;      // the end of what write() gave to the file
  s::int64_t mBase = 0;         // offset of the window
  s::size_t mFilled = 0;        // its bytes
  s::size_t mDirtyStart = 0;    // those not written yet, if there are any
  s::size_t mDirtyEnd = 0;
  s::size_t mAhead = FIRST_READ;        // bytes of the next read
  bool mSeekable;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_FILE_BUFFER_H
