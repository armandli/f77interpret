#include <file_buffer.h>

#include <cerrno>
#include <cstring>

#include <algorithm>

namespace f77i {

namespace {

constexpr s::string_view READING = "cannot read the file";
constexpr s::string_view WRITING = "cannot write to the file";

} // namespace

bool FileBuffer::move_to(s::int64_t offset) {
  if (mAt == offset) return true;
  if (mSeekable) {
    mAt = mStream.seek(offset) ? offset : -1;
    return mAt >= 0;
  }
  if (mAt < 0) mAt = 0;
  char skipped[4096];
  while (mAt < offset) {
    auto size = s::min<s::int64_t>(offset - mAt, sizeof skipped);
    s::int64_t count = mStream.read(skipped, static_cast<s::size_t>(size));
    if (count < 0) return false;
    if (count == 0) return true;        // the end: the next read finds it too
    mAt += count;
  }
  if (mAt == offset) return true;
  errno = ESPIPE;
  return false;
}

s::int64_t FileBuffer::read(s::int64_t offset, char* to, s::size_t size) {
  s::int64_t total = 0;
  while (size > 0) {
    s::int64_t count = 0;
    if (not holds(offset) and size >= CAPACITY) {
      flush();
      if (failed()) return -1;
      if (move_to(offset)) count = mStream.read(to, size);
      else count = -1;
      if (count < 0) {
        fail(READING);
        mAt = -1;
        return -1;
      }
      if (count == 0) break;
      mAt += count;
    } else {
      if (not holds(offset)) {
        if (not load(offset, size)) return -1;
        if (not holds(offset)) break;
      }
      auto at = static_cast<s::size_t>(offset - mBase);
      s::size_t part = s::min(size, mFilled - at);
      s::memcpy(to, mData.get() + at, part);
      count = static_cast<s::int64_t>(part);
    }
    offset += count;
    to += count;
    size -= static_cast<s::size_t>(count);
    total += count;
  }
  return total;
}

bool FileBuffer::load(s::int64_t offset, s::size_t size) {
  flush();
  if (failed()) return false;
  bool goes_on = mFilled != 0 and
                 offset == mBase + static_cast<s::int64_t>(mFilled);
  bool back = mSeekable and offset < mBase;
  mAhead = goes_on ? s::min(4 * mAhead, CAPACITY) : FIRST_READ;
  s::size_t most = s::max(mAhead, size);
  s::int64_t end = offset + static_cast<s::int64_t>(size);
  // before the window: records are read backwards (BACKSPACE)
  drop_window(back ? s::max<s::int64_t>(end - s::int64_t(most), 0) : offset);
  need_memory();
  if (not move_to(mBase)) {
    fail(READING);
    return false;
  }
  while (mBase + static_cast<s::int64_t>(mFilled) < end) {
    s::int64_t count = mStream.read(mData.get() + mFilled, most - mFilled);
    if (count < 0) {
      fail(READING);
      mAt = -1;
      return false;
    }
    if (count == 0) break;
    mFilled += static_cast<s::size_t>(count);
    mAt += count;
  }
  return true;
}

void FileBuffer::write_through(
    s::int64_t offset,
    const char* from,
    s::size_t size)
{
  // a pipe is where the last write was, whatever it took of it
  if (not mSeekable and mAt < 0) mAt = offset;
  s::size_t written = move_to(offset) ? mStream.write(from, size) : 0;
  s::int64_t end = offset + static_cast<s::int64_t>(written);
  if (written != 0) mWritten = s::max(mWritten, end);
  if (written == size) {
    mAt = end;
    return;
  }
  fail(WRITING);
  mLost = s::min(mLost, offset);
  mAt = -1;
}

void FileBuffer::write(
    s::int64_t offset,
    const char* from,
    s::size_t size)
{
  if (size == 0) return;
  auto at = static_cast<s::size_t>(offset - mBase);
  if (offset < mBase or at > mFilled or size > CAPACITY - at) {
    flush();
    if (failed()) return;
    if (size >= CAPACITY) {
      drop_window(offset + static_cast<s::int64_t>(size));
      return write_through(offset, from, size);
    }
    drop_window(offset);
    at = 0;
  }
  // what is between two pieces may be older than what the file has by now
  if (mDirtyEnd != 0 and (at > mDirtyEnd or at + size < mDirtyStart)) {
    flush();
    if (failed()) return;
  }
  need_memory();
  s::memcpy(mData.get() + at, from, size);
  if (mDirtyEnd == 0) mDirtyStart = at;
  mDirtyStart = s::min(mDirtyStart, at);
  mDirtyEnd = s::max(mDirtyEnd, at + size);
  mFilled = s::max(mFilled, at + size);
}

void FileBuffer::patch(
    s::int64_t offset,
    const char* from,
    s::size_t size)
{
  s::int64_t end = offset + static_cast<s::int64_t>(size);
  if (end <= mBase) return write_through(offset, from, size);
  write(offset, from, size);
}

void FileBuffer::fill(s::int64_t offset, char c, s::int64_t count) {
  char block[4096];
  s::memset(block, c, static_cast<s::size_t>(
      s::min<s::int64_t>(count, sizeof block)));
  while (count > 0 and not failed()) {
    s::int64_t size = s::min<s::int64_t>(count, sizeof block);
    write(offset, block, static_cast<s::size_t>(size));
    offset += size;
    count -= size;
  }
}

void FileBuffer::flush() {
  if (mDirtyEnd == 0) return;
  s::size_t start = s::exchange(mDirtyStart, 0);
  s::size_t size = s::exchange(mDirtyEnd, 0) - start;
  write_through(mBase + static_cast<s::int64_t>(start), mData.get() + start,
                size);
  // what the window has is not in the file
  if (mAt < 0) drop_window(mBase);
}

void FileBuffer::cut_window(s::int64_t offset) {
  if (offset < mBase) {
    drop_window(offset);
  } else {
    auto size = static_cast<s::size_t>(offset - mBase);
    mFilled = s::min(mFilled, size);
    mDirtyEnd = size > mDirtyStart ? s::min(mDirtyEnd, size) : 0;
    if (mDirtyEnd == 0) mDirtyStart = 0;
  }
  flush();
}

void FileBuffer::cut_file(s::int64_t offset) {
  mWritten = s::min(mWritten, offset);
  if (mStream.is_file() and mStream.size() > offset and
      not mStream.truncate(offset))
    fail("cannot end the file");
}

} // namespace f77i
