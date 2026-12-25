#include <record_reader.h>

#include <cstring>

#include <new>

namespace f77i {

void UnitReader::start(s::int64_t offset) {
  start_record();
  mStart = mNext = mFilled = 0;
  mBase = offset;
  mRead = FIRST_READ;
  mFound = mCut = false;
}

bool UnitReader::load() {
  if (mPastEnd)
    return fail(IoError::AFTER_END, "the file is positioned after its end");
  if (not mCut and not find_line()) return false;
  const char* data = mData.get();
  s::size_t end = mLineEnd;
  if (end > mStart and data[end - 1] == '\r') --end;
  mFixed = end - mStart >= mRecl ? mRecl : 0;
  if (mFixed != 0) end = mStart + mRecl;
  auto* cut = end == mStart ? nullptr : static_cast<const char*>(
      s::memchr(data + mStart, '\r', end - mStart));
  mCut = cut != nullptr;
  if (mCut) {
    end = static_cast<s::size_t>(cut - data);
    mFixed = 0;
  }
  mText = data + mStart;
  mLength = end - mStart;
  mReady = true;
  return true;
}

bool UnitReader::open_line() {
  if (mPastEnd)
    return fail(IoError::AFTER_END, "the file is positioned after its end");
  if (mReady) mStart += s::min(mPos, mLength);
  start_record();
  mCut = false;
  if (not find_line()) return false;
  mText = mData.get() + mStart;
  mLength = mLineEnd - mStart;
  mFixed = 0;
  mReady = true;
  return true;
}

bool UnitReader::find_line() {
  // a line is searched once, however many statements read it
  if (mFound and (mStart < mLineEnd or not ends_file())) return true;
  s::size_t searched = 0;       // bytes of the line without a newline
  for (;;) {
    const char* from = mData.get() + mStart + searched;
    s::size_t left = mFilled - mStart - searched;
    auto* newline = left == 0 ? nullptr : static_cast<const char*>(
        s::memchr(from, '\n', left));
    if (newline != nullptr) {
      mLineEnd = static_cast<s::size_t>(newline - mData.get());
      mNext = mLineEnd + 1;
      return mFound = true;
    }
    searched += left;
    s::int64_t count = fill();
    if (count < 0) {
      mStatus = system_error("cannot read the file");
      return false;
    }
    if (count > 0) continue;
    if (searched == 0) {
      mPastEnd = true;
      return fail(IoError::END_OF_FILE, "the file has no more records");
    }
    mLineEnd = mNext = mFilled;
    return mFound = true;
  }
}

s::int64_t UnitReader::fill() {
  if (mCounts) count_lines();
  if (mStart == mFilled and mStart != 0) {
    mBase += static_cast<s::int64_t>(mStart);
    mStart = mNext = mFilled = mCounted = 0;
  }
  if (mFilled == mCapacity) {
    if (mStart != 0) {
      s::memmove(mData.get(), mData.get() + mStart, mFilled - mStart);
      mBase += static_cast<s::int64_t>(mStart);
      mFilled -= mStart;
      mNext -= s::min(mNext, mStart);
      mLineEnd -= s::min(mLineEnd, mStart);
      mStart = mCounted = 0;
    } else {
      if (mCapacity >= MAX_RECORD) {
        errno = EFBIG;
        return -1;
      }
      s::size_t capacity = mCapacity == 0
          ? BUFFER_SIZE : s::min(2 * mCapacity, MAX_RECORD);
      auto* data = static_cast<char*>(s::realloc(mData.get(), capacity));
      if (data == nullptr) throw s::bad_alloc();
      static_cast<void>(mData.release());
      mData.reset(data);
      mCapacity = capacity;
    }
    if (mReady) mText = mData.get() + mStart;
  }
  s::size_t size = s::min(mCapacity - mFilled, mRead);
  mRead = s::min(4 * mRead, MAX_RECORD);
  s::int64_t count = mIn.read(mData.get() + mFilled, size);
  if (count > 0) mFilled += static_cast<s::size_t>(count);
  return count;
}

void UnitReader::next_record() {
  // at a carriage return only what a field reached is over
  mCut = mCut and mHitEnd;
  mStart = mCut ? mStart + mLength + 1 : mNext;
  mFound = mFound and mCut;
  start_record();
}

void UnitReader::leave() {
  // moves alone do not look the record up
  bool past_end = mPastEnd;
  if (not mReady and (mPos == 0 or not load())) {
    // the next READ finds the end of the file
    mPastEnd = past_end;
    return start_record();
  }
  if (mHitEnd or mPos > mLength) next_record();
}

void UnitReader::split() {
  leave();
  if (not mReady) return;
  mStart += mPos;
  start_record();
}

bool UnitReader::backspace() {
  const char* data = mData.get();
  s::size_t at = mStart + (mReady ? s::min(mPos, mLength) : 0);
  if (at > 0 and data[at - 1] == '\n') --at;
  while (at > 0 and data[at - 1] != '\n')
    --at;
  if (at == 0 and mBase != 0) return false;
  mStart = at;
  mFound = mCut = false;
  start_record();
  return true;
}

int UnitReader::get() {
  s::size_t& next = mReady ? mNext : mStart;
  if (not mReady) mFound = mCut = false;
  if (next == mFilled and fill() <= 0) return -1;
  return static_cast<unsigned char>(mData.get()[next++]);
}

void UnitReader::count_lines() {
  if (mCounted >= mStart) return;
  const char* data = mData.get();
  mLines += static_cast<int>(s::count(data + mCounted, data + mStart, '\n'));
  mInLine = data[mStart - 1] != '\n';
  mCounted = mStart;
}

bool UnitReader::next_line(s::string& line) {
  mCounts = true;
  count_lines();
  bool rest = mReady or mInLine;
  start_record();
  for (;;) {
    mPastEnd = mFound = mCut = false;
    if (not find_line()) {
      // a READ finds the end itself
      mPastEnd = false;
      return false;
    }
    if (not rest) line.assign(mData.get() + mStart, mLineEnd - mStart);
    mStart = mNext;
    mFound = false;
    count_lines();
    if (not rest) return true;
    rest = false;
  }
}

bool InternalReader::open_line() {
  return mLeft == 0 ? fail_end() : ready();
}

bool InternalReader::load() {
  if (mLeft == 0 and mArray) return fail_end();
  mLength = mLeft == 0 ? 0 : mSize;
  mReady = true;
  return true;
}

} // namespace f77i
