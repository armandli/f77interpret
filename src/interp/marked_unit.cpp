#include <marked_unit.h>

#include <cerrno>
#include <cstring>

#include <algorithm>
#include <utility>

namespace f77i {

namespace {

// of a marker, also of INT32_MIN
s::int64_t part_length(s::int32_t marker) {
  return s::abs(s::int64_t{marker});
}

} // namespace

// Records that could not be written are gone as a whole, and the unit is
// after the last one that is in the file.
IoStatus MarkedUnit::take_status() {
  s::int64_t lost = mBuffer.lost();
  if (lost != INT64_MAX and mBuffer.is_seekable()) {
    mPos = lost >= mRecord ? mRecord : mWritten;
    mBuffer.take_back(mPos);
  }
  return mBuffer.take_status();
}

s::int64_t MarkedUnit::read_marker(s::int64_t offset, s::int32_t& value) {
  char bytes[MARKER];
  s::int64_t count = mBuffer.read(offset, bytes, sizeof bytes);
  if (count == MARKER) s::memcpy(&value, bytes, sizeof value);
  return count;
}

void MarkedUnit::open_part(s::int32_t marker) {
  mPos += MARKER;
  mLeft = part_length(marker);
  mMore = marker < 0;
}

bool MarkedUnit::fail_corrupt() {
  mPos = mBuffer.is_seekable() ? mBuffer.size() : mPos;
  mLeft = 0;
  mMore = false;
  return fail(IoError::CORRUPT_FILE,
              "the file ends within an unformatted record");
}

bool MarkedUnit::start_read(const Transfer&, IoStatus& status) {
  s::int32_t marker = 0;
  s::int64_t count = mBuffer.failed() ? -1 : read_marker(mPos, marker);
  if (count >= 0) mDropped = false;
  if (count < 0) {
    status = take_status();
  } else if (count == 0) {
    status = mPastEnd
        ? IoStatus{"the file is positioned after its end", IoError::AFTER_END}
        : IoStatus{"the file has no more records", IoError::END_OF_FILE};
    mPastEnd = true;
  } else if (count < MARKER) {
    mPos += count;
    status = {"the file ends within the marker of an unformatted record",
              IoError::BAD_MARKER};
  }
  if (status.failed()) return false;
  mRecord = mPos;
  open_part(marker);
  mRoom = mRecl;
  mPastEnd = mAtEnd = false;
  return true;
}

bool MarkedUnit::next_part() {
  mPos += MARKER;
  s::int32_t marker = 0;
  s::int64_t count = read_marker(mPos, marker);
  if (count < 0) return fail_buffer();
  if (count < MARKER) return fail_corrupt();
  open_part(marker);
  return true;
}

bool MarkedUnit::read(char* to, s::size_t size) {
  s::int64_t want = s::min(static_cast<s::int64_t>(size), mRoom);
  bool fits = static_cast<s::size_t>(want) == size;
  while (want > 0) {
    if (mLeft == 0) {
      if (not mMore) {
        fits = false;
        break;
      }
      if (not next_part()) return false;
      continue;
    }
    s::int64_t part = s::min(want, mLeft);
    s::int64_t count = mBuffer.read(mPos, to, static_cast<s::size_t>(part));
    if (count < 0) return fail_buffer();
    if (count < part) return fail_corrupt();
    to += count;
    mPos += count;
    mLeft -= count;
    mRoom -= count;
    want -= count;
  }
  if (fits) return true;
  return fail(IoError::SHORT_RECORD, "the unformatted record has fewer bytes "
              "than the input list");
}

bool MarkedUnit::finish_read() {
  for (;;) {
    mPos += mLeft;
    mLeft = 0;
    if (not mMore) break;
    if (not next_part()) return false;
  }
  // the marker may be missing at the end of the file
  s::int32_t marker = 0;
  if (read_marker(mPos, marker) == MARKER) mPos += MARKER;
  else if (mBuffer.failed()) return fail_buffer();
  else if (mBuffer.is_seekable()) mPos = mBuffer.size();
  return true;
}

void MarkedUnit::stop_read(IoError error) {
  if (error == IoError::SHORT_RECORD and not finish_read())
    error = RawRecord::status().error;
  // the next READ takes the record again; a pipe does not have it any more
  if (is_system_error(error) and mBuffer.is_seekable()) mPos = mRecord;
}

bool MarkedUnit::start_write(const Transfer&, IoStatus& status) {
  if (not mBuffer.failed() and not mAtEnd) mBuffer.truncate(mPos);
  // a record that a pipe gets must be in the buffer until its length is known
  if (not mBuffer.is_seekable()) mBuffer.restart(mPos);
  if (mBuffer.failed()) {
    status = take_status();
    mDropped = true;
    return false;
  }
  mAtEnd = true;
  mPastEnd = mLater = mDropped = false;
  mRecord = mPos;
  if (mBuffer.unwritten() >= mPos) mWritten = mPos;
  mRoom = mRecl;
  start_part();
  return true;
}

void MarkedUnit::start_part() {
  static constexpr char NOTHING[MARKER] = {};
  mPart = mPos;
  mBuffer.write(mPos, NOTHING, sizeof NOTHING);
  mPos += MARKER;
}

void MarkedUnit::end_part(bool more) {
  auto length = static_cast<s::int32_t>(mPos - mPart - MARKER);
  s::int32_t before = more ? -length : length;
  s::int32_t after = mLater ? -length : length;
  char bytes[MARKER];
  s::memcpy(bytes, &after, sizeof bytes);
  mBuffer.write(mPos, bytes, sizeof bytes);
  mPos += MARKER;
  s::memcpy(bytes, &before, sizeof bytes);
  mBuffer.patch(mPart, bytes, sizeof bytes);
}

bool MarkedUnit::write(const char* from, s::size_t size) {
  if (size > static_cast<s::size_t>(mRoom))
    return fail(IoError::SHORT_RECORD, "the output does not fit in a record "
                "of RECL= bytes");
  if (not mBuffer.is_seekable() and
      static_cast<s::int64_t>(size) >
          s::int64_t{FileBuffer::CAPACITY} - MARKER - (mPos - mRecord)) {
    errno = ESPIPE;
    return fail(system_error("a pipe takes no unformatted record of this "
                             "length"));
  }
  mRoom -= static_cast<s::int64_t>(size);
  while (size > 0) {
    s::int64_t left = mMaxPart - (mPos - mPart - MARKER);
    if (left == 0) {
      end_part(true);
      mLater = true;
      start_part();
      left = mMaxPart;
    }
    s::size_t part = s::min(size, static_cast<s::size_t>(left));
    mBuffer.write(mPos, from, part);
    from += part;
    size -= part;
    mPos += static_cast<s::int64_t>(part);
  }
  return true;
}

bool MarkedUnit::stop_write(bool failed) {
  // take_status() drops a record that the system refused
  mDropped = failed;
  if (failed and not mBuffer.failed()) {
    mPos = mRecord;
    mBuffer.take_back(mPos);
  } else if (not mBuffer.failed()) {
    end_part(false);
  }
  if (mBuffer.failed()) {
    mDropped = true;
    return false;
  }
  if (mBuffer.unwritten() >= mRecord) mWritten = mRecord;
  return true;
}

void MarkedUnit::flush() {
  // a program's FLUSH also asks for what others have written since
  if (mBuffer.is_seekable()) mBuffer.restart(mPos);
  else if (not is_busy()) mBuffer.flush();
}

IoStatus MarkedUnit::finish() {
  // the program ends within a WRITE
  if (is_busy() and mAtEnd) static_cast<void>(stop_write(true));
  mBuffer.flush();
  return take_status();
}

IoStatus MarkedUnit::move_to_start() {
  mBuffer.flush();
  if (mBuffer.failed()) return take_status();
  if (not mBuffer.is_seekable()) {
    errno = ESPIPE;
    return system_error("cannot rewind the unit");
  }
  mPos = 0;
  mAtEnd = mPastEnd = mDropped = false;
  return {};
}

IoStatus MarkedUnit::move_back() {
  static constexpr s::string_view WHAT = "cannot backspace the unit";
  mBuffer.flush();
  if (mBuffer.failed()) return take_status();
  if (mPastEnd) {               // before the endfile record
    mPastEnd = false;
    return {};
  }
  if (not mBuffer.is_seekable()) {
    errno = ESPIPE;
    return system_error(WHAT);
  }
  if (mPos == 0) return {};
  if (not is_readable()) {
    errno = EBADF;
    return system_error(WHAT);
  }
  if (s::exchange(mDropped, false)) return {};
  s::int64_t start = mPos;
  s::int32_t marker = 0;
  do {
    s::int64_t count = start < MARKER ? 0
                                      : read_marker(start - MARKER, marker);
    if (count < 0) return take_status();
    start -= part_length(marker) + 2 * MARKER;
    if (count < MARKER or start < 0) {  // no marker of a record
      errno = EINVAL;
      return system_error(WHAT);
    }
  } while (marker < 0);
  mPos = start;
  mAtEnd = false;
  return {};
}

IoStatus MarkedUnit::end_file() {
  if (mPastEnd)
    return {"ENDFILE on a file that is positioned after its end",
            IoError::OPTION_CONFLICT};
  mBuffer.flush();
  if (mBuffer.failed()) return take_status();
  if (not mStream->truncate(mPos))
    return system_error("cannot end the file");
  mBuffer.truncate(mPos);
  mPastEnd = true;
  mDropped = false;
  return {};
}

// Whether the next WRITE ends the file stays as it was (libgfortran).
void MarkedUnit::leave_records() {
  mPastEnd = mDropped = false;
  // an error of a later write takes back nothing from before it
  mRecord = mPos;
  if (mBuffer.unwritten() >= mPos) mWritten = mPos;
}

int MarkedUnit::get_byte() {
  char c = 0;
  if (mBuffer.failed() or mBuffer.read(mPos, &c, 1) != 1) return -1;
  ++mPos;
  leave_records();
  return static_cast<unsigned char>(c);
}

bool MarkedUnit::put_byte(char c) {
  if (mBuffer.failed()) return false;
  leave_records();
  mBuffer.write(mPos, &c, 1);
  ++mPos;
  return not mBuffer.failed();
}

// After a WRITE the next one does not end the file (libgfortran).
bool MarkedUnit::move_to(s::int64_t offset) {
  mBuffer.flush();
  if (mBuffer.failed()) return false;
  mPos = offset;
  leave_records();
  return true;
}

IoStatus MarkedUnit::move_to_end() {
  mBuffer.flush();
  if (mBuffer.failed()) return take_status();
  // a pipe is where it is
  if (mBuffer.is_seekable()) mPos = mBuffer.size();
  mAtEnd = mPastEnd = mDropped = false;
  return {};
}

} // namespace f77i
