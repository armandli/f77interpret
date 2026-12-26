#include <record_writer.h>

#include <algorithm>
#include <new>

namespace f77i {

bool RecordWriter::move_to(s::size_t position) {
  mEnd = end();
  s::size_t filled = length();
  mPos = mStart + s::min(position, filled);
  if (position <= filled) return true;
  s::size_t blanks = position - filled;
  char* to = take(blanks);
  if (to != nullptr) s::memset(to, ' ', blanks);
  return to != nullptr;
}

void UnitWriter::open(bool stream) {
  mStream = stream;
  mOpenEnd = false;
  if (mData != nullptr) return;
  mData.reset(static_cast<char*>(s::malloc(BUFFER_SIZE)));
  if (mData == nullptr) throw s::bad_alloc();
  mPos = mStart = mEnd = mData.get();
  mBufferEnd = mData.get() + BUFFER_SIZE;
  set_limit();
}

bool UnitWriter::next_record() {
  if (mOpenEnd) {
    // what a move to the left leaves after the position stays (libgfortran)
    mEnd = end();
    mStart = mPos;
    mGone = 0;
    if (mEachRecord) flush();   // a prompt
    set_limit();
    return true;
  }
  mPos = end();
  // the buffer is full, and the record may be the longest there may be
  if (mPos == mBufferEnd) write(static_cast<s::size_t>(mPos - mData.get()));
  if (failed()) mPos = mData.get();
  else *mPos++ = '\n';
  mStart = mEnd = mPos;
  mGone = 0;
  mPartial = false;
  if (mEachRecord or mPos - mData.get() >= s::ptrdiff_t{BUFFER_SIZE}) flush();
  set_limit();
  return true;
}

void UnitWriter::end_statement() { next_record(); }

bool UnitWriter::put_character(char c) {
  open(false);
  char* place = take(1);
  if (place == nullptr) return false;
  *place = c;
  keep_open();
  next_record();
  if (mStart - mData.get() >= s::ptrdiff_t{BUFFER_SIZE}) flush();
  return not failed();
}

void UnitWriter::abandon() {
  mPos = mEnd = mStart;
  mOpenEnd = false;
  if (mPartial or failed()) next_record();
  mPartial = false;
}

void UnitWriter::put(s::string_view text) {
  bool file = mOut.keeps_whole_lines();
  s::int64_t start = file ? mOut.offset() : -1;
  if (start != mAt) mLine = start;
  s::size_t written = mOut.write(text.data(), text.size());
  if (written < text.size())
    mStatus = system_error("cannot write to the file");
  if (not file) return;
  mAt = start + static_cast<s::int64_t>(written);
  s::size_t newline = text.substr(0, written).rfind('\n');
  if (newline != s::string_view::npos)
    mLine = start + static_cast<s::int64_t>(newline) + 1;
  if (failed() and mLine < mAt and mOut.offset() == mAt and
      mOut.size() == mAt and mOut.truncate(mLine) and mOut.seek(mLine))
    mAt = mLine;
}

void UnitWriter::write(s::size_t count) {
  if (count == 0) return;
  char* data = mData.get();
  if (not failed()) put({data, count});
  auto left = static_cast<s::size_t>(end() - data) - count;
  s::memmove(data, data + count, left);
  auto open = static_cast<s::size_t>(mStart - data);
  if (count > open) mGone += count - open;
  mPos -= count;
  mEnd -= s::min<s::ptrdiff_t>(mEnd - data, s::ptrdiff_t(count));
  mStart -= s::min<s::ptrdiff_t>(mStart - data, s::ptrdiff_t(count));
  set_limit();
}

bool UnitWriter::make_room(s::size_t size) {
  if (size > mRecl - mGone - position()) return false;
  if (mStream and mPos >= mEnd) {
    mPartial = mPartial or end() != mStart;
    write(static_cast<s::size_t>(end() - mData.get()));
  } else {
    flush();
  }
  auto at = static_cast<s::size_t>(mPos - mData.get());
  if (size > MAX_RECORD - at) return false;
  auto capacity = static_cast<s::size_t>(mBufferEnd - mData.get());
  if (size <= capacity - at) return true;
  capacity = s::max(s::min(2 * capacity, MAX_RECORD), at + size);
  auto* data = static_cast<char*>(s::realloc(mData.get(), capacity));
  if (data == nullptr) return false;
  auto farthest = mEnd - mData.get();
  static_cast<void>(mData.release());
  mData.reset(data);
  mStart = data;
  mPos = data + at;
  mEnd = data + farthest;
  mBufferEnd = data + capacity;
  set_limit();
  return true;
}

bool InternalWriter::next_record() {
  end_statement();
  if (mLeft <= 1) return false;
  --mLeft;
  start(mPlaces.dims == nullptr
            ? mLimit
            : reinterpret_cast<char*>(
                  static_cast<s::uintptr_t>(mPlaces.at(mCount - mLeft))),
        mSize);
  return true;
}

void InternalWriter::end_statement() {
  if (mLeft == 0) return;
  s::memset(end(), ' ', static_cast<s::size_t>(mLimit - end()));
}

} // namespace f77i
