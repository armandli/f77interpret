#include <text_unit.h>

#include <cerrno>

#include <algorithm>
#include <string_view>
#include <utility>

namespace f77i {

IoStatus TextUnit::settle() {
  if (mMode == Mode::WRITING) {
    mMode = Mode::IDLE;
    return finish();
  }
  if (mMode == Mode::IDLE or mStream->offset() < 0) return {};
  mMode = Mode::IDLE;
  if (not mStream->seek(mReader.offset()))
    return system_error("cannot move in the file");
  return {};
}

void TextUnit::start_reader() {
  if (mMode == Mode::READING) return;
  s::int64_t offset = mStream->offset();
  // what a pipe has given already stays
  if (offset >= 0) mReader.start(offset);
  mMode = Mode::READING;
}

bool TextUnit::start_read(const Transfer& transfer, IoStatus& status) {
  if (mOpenRecord)
    status = {"READ after a WRITE that left its record open",
              IoError::BAD_OPTION};
  else if (mMode != Mode::READING)
    status = settle();
  if (status.failed()) return false;
  mDropped = mWrote = false;
  start_reader();
  mReader.begin();
  mList = transfer.list;
  return true;
}

void TextUnit::stop_read(IoError error) {
  if (mList) {
    // the editor has moved the reader to where the unit goes on; a text may
    // have gone up to the end of the file
    if (error == IoError::NONE or error == IoError::READ_VALUE)
      mReader.set_past_end(false);
    return mReader.split();
  }
  switch (error) {
  case IoError::NONE:
    if (mReader.is_kept()) mReader.split();

  break; case IoError::FORMAT:
    mReader.leave();

  break; case IoError::READ_VALUE: case IoError::READ_OVERFLOW:
  case IoError::END_OF_RECORD:
    mReader.next_record();

  break; case IoError::END_OF_FILE:
    if (mReader.is_over()) mReader.split_long();

  break; default:
    break;
  }
}

bool TextUnit::start_write(const Transfer& transfer, IoStatus& status) {
  if (mMode != Mode::WRITING or not mWrote) {
    status = settle();
    if (status.failed()) return false;
    if (not mWrote and mStream->is_file() and
        not mStream->truncate(mStream->offset())) {
      status = system_error("cannot end the file");
      return false;
    }
    mMode = Mode::WRITING;
    mWrote = true;
  }
  mReader.set_past_end(false);
  mDropped = false;
  mWriter.open(transfer.list);
  return true;
}

bool TextUnit::stop_write(bool failed) {
  if (mWriter.failed()) {
    mWriter.abandon();
    mOpenRecord = false;
  } else if (failed) {
    mOpenRecord = mOpenRecord or mWriter.length() != 0;
  } else {
    mOpenRecord = mWriter.is_kept();
    mWriter.end_statement();
  }
  mDropped = mWriter.failed();
  return not mDropped;
}

IoStatus TextUnit::move_to_start() {
  if (mStream->offset() < 0) {
    errno = ESPIPE;
    return system_error("cannot rewind the unit");
  }
  IoStatus status = settle();
  if (status.failed()) return status;
  if (not mStream->seek(0)) return system_error("cannot rewind the unit");
  mReader.set_past_end(false);
  mOpenRecord = mDropped = mWrote = false;
  return {};
}

IoStatus TextUnit::move_back() {
  static constexpr s::string_view WHAT = "cannot backspace the unit";
  if (mStream->offset() < 0) {
    errno = ESPIPE;
    return system_error(WHAT);
  }
  mWrote = false;
  bool past_end = mReader.is_past_end();
  if (not past_end and mMode == Mode::READING and mReader.backspace())
    return {};
  // a record that a failed WRITE left open is gone with settle()
  bool dropped = s::exchange(mDropped, false) or
                 (mMode == Mode::WRITING and mWriter.can_drop());
  IoStatus status = settle();
  if (status.failed()) return status;
  if (past_end) {               // before the endfile record
    mReader.set_past_end(false);
    return {};
  }
  char block[4096];
  s::int64_t end = mStream->offset();
  if (end > 0 and not is_readable()) {
    errno = EBADF;
    return system_error(WHAT);
  }
  bool last = true;             // the newline before the position is passed
  if (mStream->is_file()) {
    // FSEEK may have moved beyond the end: that is in a record without a
    // newline, which starts after the last one (libgfortran)
    s::int64_t size = s::max<s::int64_t>(mStream->size(), 0);
    if (end > size) {
      end = size;
      last = false;
    }
  }
  while (end > 0) {
    s::int64_t start = s::max<s::int64_t>(end - s::int64_t{sizeof block}, 0);
    auto size = static_cast<s::size_t>(end - start);
    if (not mStream->seek(start)) return system_error(WHAT);
    for (s::size_t got = 0; got < size;) {
      s::int64_t count = mStream->read(block + got, size - got);
      if (count == 0) errno = EIO;      // another program cut the file
      if (count <= 0) return system_error(WHAT);
      got += static_cast<s::size_t>(count);
    }
    if (last and block[size - 1] == '\n') {
      if (dropped) break;       // it had no text of an earlier WRITE
      --size;
    }
    last = false;
    s::size_t newline = s::string_view(block, size).rfind('\n');
    if (newline != s::string_view::npos) {
      end = start + static_cast<s::int64_t>(newline) + 1;
      break;
    }
    end = start;
  }
  if (not mStream->seek(end)) return system_error(WHAT);
  return {};
}

IoStatus TextUnit::end_file() {
  if (mReader.is_past_end())
    return {"ENDFILE on a file that is positioned after its end",
            IoError::OPTION_CONFLICT};
  IoStatus status = settle();
  if (status.failed()) return status;
  if (not mStream->truncate(mStream->offset()))
    return system_error("cannot end the file");
  mReader.set_past_end(true);
  mDropped = mWrote = false;
  return {};
}

IoStatus TextUnit::move_to_end() {
  IoStatus status = settle();
  if (status.failed()) return status;
  // a pipe is where it is
  if (mStream->is_file() and not mStream->seek_end())
    return system_error("cannot move to the end of the file");
  mReader.set_past_end(false);
  mDropped = mWrote = false;
  return {};
}

int TextUnit::get_byte() {
  if (mMode != Mode::READING and settle().failed()) return -1;
  mOpenRecord = mDropped = false;
  start_reader();
  return mReader.get_rest();
}

bool TextUnit::put_byte(char c) {
  if (mMode != Mode::WRITING) {
    if (settle().failed()) return false;
    mMode = Mode::WRITING;
  }
  mReader.set_past_end(false);
  mOpenRecord = mDropped = false;
  return mWriter.put_character(c);
}

bool TextUnit::move_to(s::int64_t offset) {
  if (settle().failed()) return false;
  mReader.set_past_end(false);
  mOpenRecord = mDropped = false;
  return mStream->seek(offset);
}

int TextUnit::get() {
  if (mMode != Mode::READING) {
    mReader.start(s::max<s::int64_t>(mStream->offset(), 0));
    mMode = Mode::READING;
  }
  return mReader.get();
}

bool TextUnit::next_line(s::string& line) {
  if (mMode != Mode::READING) {
    mReader.start(0);
    mMode = Mode::READING;
  }
  return mReader.next_line(line);
}

s::int64_t TextUnit::offset() {
  if (mMode == Mode::READING) return mReader.offset();
  return mStream->offset() + static_cast<s::int64_t>(mWriter.buffered());
}

s::int64_t TextUnit::size() {
  s::int64_t written = mStream->size();
  return mMode == Mode::WRITING ? s::max(written, offset()) : written;
}

} // namespace f77i
