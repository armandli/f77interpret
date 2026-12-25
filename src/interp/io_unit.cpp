#include <io_unit.h>

namespace f77i {

IoStatus recursive_use() {
  return {"recursive I/O: a function uses the unit of the I/O statement "
          "that calls it", IoError::RECURSIVE};
}

// In the order of libgfortran, which looks at a format before it asks
// whether the unit takes one.
bool IoUnit::check(const Transfer& transfer, IoStatus& status) const {
  if (transfer.format_error != nullptr)
    status = {*transfer.format_error, IoError::FORMAT};
  else if (transfer.has_rec and not is_direct())
    status = {"REC= needs a unit that is open for direct access",
              IoError::OPTION_CONFLICT};
  else if (transfer.formatted != is_formatted())
    status = {transfer.formatted
                  ? "formatted I/O on a unit that is open for unformatted I/O"
                  : "unformatted I/O on a unit that is open for formatted I/O",
              IoError::OPTION_CONFLICT};
  else if (not transfer.has_rec)
    status = {"I/O on a unit that is open for direct access needs REC=",
              IoError::MISSING_OPTION};
  return not status.failed();
}

bool IoUnit::begin_read(const Transfer& transfer, IoStatus& status) {
  if (mBusy) status = recursive_use();
  else if (not mReadable)
    status = {"the unit is open for writing only", IoError::BAD_ACTION};
  if (status.failed() or not accepts(transfer, status)) return false;
  opened_at = Position::MOVED;
  mBusy = start_read(transfer, status);
  if (status.error == IoError::END_OF_FILE) opened_at = Position::APPEND;
  return mBusy;
}

bool IoUnit::begin_write(const Transfer& transfer, IoStatus& status) {
  if (mBusy) status = recursive_use();
  else if (not mWritable)
    status = {"the unit is open for reading only", IoError::BAD_ACTION};
  if (status.failed() or not accepts(transfer, status)) return false;
  opened_at = Position::MOVED;
  return mBusy = start_write(transfer, status);
}

IoStatus IoUnit::rewind() {
  if (mBusy) return recursive_use();
  IoStatus result = move_to_start();
  if (not result.failed()) opened_at = Position::REWIND;
  return result;
}

IoStatus IoUnit::backspace() {
  if (mBusy) return recursive_use();
  opened_at = Position::MOVED;
  return move_back();
}

IoStatus IoUnit::endfile() {
  if (mBusy) return recursive_use();
  opened_at = Position::MOVED;
  return end_file();
}

IoStatus IoUnit::open_at_end() {
  opened_at = Position::APPEND;
  return move_to_end();
}

IoStatus IoUnit::close() {
  IoStatus result = finish();
  if (not mStream->close() and not result.failed())
    result = system_error("cannot close the file");
  return result;
}

IoUnit::Position IoUnit::position() {
  if (opened_at != Position::MOVED) return opened_at;
  if (not mStream->is_file()) return Position::ASIS;
  s::int64_t at = offset();
  return at == 0 ? Position::REWIND
       : at == size() ? Position::APPEND : Position::MOVED;
}

} // namespace f77i
