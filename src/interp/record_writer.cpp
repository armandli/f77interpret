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
  mLimit = mData.get() + BUFFER_SIZE;
}

bool UnitWriter::next_record() {
  if (mOpenEnd) {
    // what a move to the left leaves after the position stays (libgfortran)
    mEnd = end();
    mStart = mPos;
    if (mEachRecord) flush();   // a prompt
    return true;
  }
  mPos = end();
  char* newline = take(1);
  if (newline == nullptr) {     // the longest record there may be
    write(static_cast<s::size_t>(mPos - mData.get()));
    newline = take(1);
  }
  *newline = '\n';
  mStart = mEnd = mPos;
  mPartial = false;
  if (mEachRecord or mPos - mData.get() >= s::ptrdiff_t{BUFFER_SIZE}) flush();
  return true;
}

void UnitWriter::end_statement() { next_record(); }

void UnitWriter::abandon() {
  mPos = mEnd = mStart;
  mOpenEnd = false;
  if (mPartial) next_record();
  mPartial = false;
}

void UnitWriter::write(s::size_t count) {
  if (count == 0) return;
  char* data = mData.get();
  if (not mOut.write(data, count) and not mStatus.failed())
    mStatus = system_error("cannot write to the file");
  auto left = static_cast<s::size_t>(end() - data) - count;
  s::memmove(data, data + count, left);
  mPos -= count;
  mEnd -= s::min<s::ptrdiff_t>(mEnd - data, s::ptrdiff_t(count));
  mStart -= s::min<s::ptrdiff_t>(mStart - data, s::ptrdiff_t(count));
}

bool UnitWriter::make_room(s::size_t size) {
  if (mStream and mPos >= mEnd) {
    mPartial = mPartial or end() != mStart;
    write(static_cast<s::size_t>(end() - mData.get()));
  } else {
    flush();
  }
  auto at = static_cast<s::size_t>(mPos - mData.get());
  if (size > MAX_RECORD - at) return false;
  auto capacity = static_cast<s::size_t>(mLimit - mData.get());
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
  mLimit = data + capacity;
  return true;
}

bool InternalWriter::next_record() {
  end_statement();
  if (mLeft <= 1) return false;
  --mLeft;
  mPos = mStart = mEnd = mLimit;
  mLimit += mSize;
  return true;
}

void InternalWriter::end_statement() {
  if (mLeft == 0) return;
  s::memset(end(), ' ', static_cast<s::size_t>(mLimit - end()));
}

} // namespace f77i
