#include <direct_unit.h>

#include <algorithm>
#include <new>

namespace f77i {

bool DirectUnit::find_record(s::int64_t rec, IoStatus& status) {
  if (rec <= 0) {
    status = {"REC= is " + s::to_string(rec) + ", but the first record is 1",
              IoError::BAD_OPTION};
    return false;
  }
  if (rec >= INT64_MAX / mRecl) {
    status = {"REC= is too large: " + s::to_string(rec), IoError::BAD_OPTION};
    return false;
  }
  if (mBuffer.failed()) {
    status = mBuffer.take_status();
    return false;
  }
  mRecord = rec;
  mDone = 0;
  return true;
}

bool DirectUnit::start_read(const Transfer& transfer, IoStatus& status) {
  if (not find_record(transfer.rec, status)) return false;
  char first;
  s::int64_t count = mBuffer.read(record_offset(), &first, 1);
  if (count < 0) status = mBuffer.take_status();
  else if (count == 0)
    status = {"the file has no record " + s::to_string(mRecord),
              IoError::BAD_OPTION};
  if (status.failed()) return false;
  if (is_formatted()) mReader.begin();
  return true;
}

void DirectUnit::stop_read(IoError error) {
  if (error == IoError::READ_VALUE or error == IoError::READ_OVERFLOW)
    pass_record();
}

bool DirectUnit::start_write(const Transfer& transfer, IoStatus& status) {
  if (not find_record(transfer.rec, status)) return false;
  if (is_formatted()) mWriter.begin();
  return true;
}

bool DirectUnit::stop_write(bool failed) {
  if (failed) return true;
  if (is_formatted()) {
    mWriter.end_statement();
  } else {
    mBuffer.fill(record_offset() + mDone, '\0', mRecl - mDone);
    pass_record();
  }
  return not mBuffer.failed();
}

int DirectUnit::get_byte() {
  char c = 0;
  if (mBuffer.failed() or mBuffer.read(mOffset, &c, 1) != 1) return -1;
  ++mOffset;
  return static_cast<unsigned char>(c);
}

bool DirectUnit::put_byte(char c) {
  if (mBuffer.failed()) return false;
  mBuffer.write(mOffset, &c, 1);
  ++mOffset;
  return not mBuffer.failed();
}

// Reads as much as the file has, in growing pieces: RECL= may be far more.
bool DirectUnit::Reader::load() {
  static constexpr s::size_t FIRST = 1 << 12;
  if (mUnit.mRecord > INT64_MAX / mUnit.mRecl)
    return fail(IoError::BAD_OPTION, "the format goes beyond the last record "
                "that there can be");
  s::int64_t offset = mUnit.record_offset();
  mLength = 0;
  for (;;) {
    if (mLength == mCapacity) {
      s::size_t capacity = s::min(s::max(FIRST, 2 * mCapacity), mFixed);
      auto* data = static_cast<char*>(s::realloc(mData.get(), capacity));
      if (data == nullptr) throw s::bad_alloc();
      static_cast<void>(mData.release());
      mData.reset(data);
      mCapacity = capacity;
    }
    s::size_t size = mCapacity - mLength;
    s::int64_t count = mUnit.mBuffer.read(
        offset + static_cast<s::int64_t>(mLength), mData.get() + mLength,
        size);
    if (count < 0) {
      mStatus = mUnit.mBuffer.take_status();
      return false;
    }
    mLength += static_cast<s::size_t>(count);
    if (static_cast<s::size_t>(count) < size or mLength == mFixed) break;
  }
  mText = mData.get();
  return mReady = true;
}

void DirectUnit::Writer::begin() {
  mPos = mStart = mEnd = mData.get();
  mOpenEnd = false;
}

bool DirectUnit::Writer::make_room(s::size_t size) {
  static constexpr s::size_t FIRST = 1 << 8;
  auto most = static_cast<s::size_t>(mUnit.mRecl);
  s::size_t at = position();
  if (size > most - at) return false;
  auto capacity = static_cast<s::size_t>(mLimit - mStart);
  capacity = s::min(s::max({FIRST, 2 * capacity, at + size}), most);
  auto farthest = mEnd - mStart;
  auto* data = static_cast<char*>(s::realloc(mData.get(), capacity));
  if (data == nullptr) return false;
  static_cast<void>(mData.release());
  mData.reset(data);
  mStart = data;
  mPos = data + at;
  mEnd = data + farthest;
  mLimit = data + capacity;
  return true;
}

bool DirectUnit::Writer::next_record() {
  // the last record that there can be is far beyond any file
  if (mUnit.mRecord >= INT64_MAX / mUnit.mRecl) return false;
  mUnit.mBuffer.write(mUnit.record_offset(), mStart, length());
  // libgfortran: what the record had after '$' stays
  if (not mOpenEnd) {
    auto done = static_cast<s::int64_t>(length());
    mUnit.mBuffer.fill(mUnit.record_offset() + done, ' ',
                       mUnit.mRecl - done);
    mUnit.pass_record();
  }
  mPos = mEnd = mStart;
  return true;
}

bool DirectUnit::Raw::read(char* to, s::size_t size) {
  s::int64_t left = mUnit.mRecl - mUnit.mDone;
  bool fits = size <= static_cast<s::size_t>(left);
  s::size_t part = fits ? size : static_cast<s::size_t>(left);
  // the last record may be shorter than RECL=: what it lacks is not stored
  if (mUnit.mBuffer.read(mUnit.record_offset() + mUnit.mDone, to, part) < 0)
    return fail(mUnit.mBuffer.take_status());
  mUnit.mDone += static_cast<s::int64_t>(part);
  if (fits) return true;
  return fail(IoError::SHORT_RECORD, "the record has fewer bytes than the "
              "input list");
}

bool DirectUnit::Raw::write(const char* from, s::size_t size) {
  if (size > static_cast<s::size_t>(mUnit.mRecl - mUnit.mDone))
    return fail(IoError::RECORD_FULL, "the output does not fit in a record "
                "of RECL= bytes");
  mUnit.mBuffer.write(mUnit.record_offset() + mUnit.mDone, from, size);
  mUnit.mDone += static_cast<s::int64_t>(size);
  return true;
}

} // namespace f77i
