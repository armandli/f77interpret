#include <io_unit.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>

#include <algorithm>
#include <initializer_list>

namespace f77i {

namespace {

s::string_view trimmed(s::string_view text) {
  return text.substr(0, text.find_last_not_of(' ') + 1);
}

// Whether text is word, which is in upper case, in any case and with blanks
// after it.
bool is_word(s::string_view text, s::string_view word) {
  text = trimmed(text);
  return s::equal(text.begin(), text.end(), word.begin(), word.end(),
                  [](char a, char b) {
                    return (a >= 'a' and a <= 'z' ? a - 'a' + 'A' : a) == b;
                  });
}

// The index in words of the value a specifier has; -1 without it, and then
// or for a value that is none of them the status says which it was.
int choice(
    const UnitSpecs& specs,
    SP kind,
    s::string_view name,
    s::initializer_list<s::string_view> words,
    IoStatus& status)
{
  if (not specs.has(kind)) return -1;
  int index = 0;
  for (s::string_view word : words) {
    if (is_word(specs[kind], word)) return index;
    ++index;
  }
  if (not status.failed())
    status = {s::string(name) + "= cannot be '" +
              s::string(trimmed(specs[kind])) + "'", IoError::BAD_OPTION};
  return -1;
}

IoStatus no_change(s::string_view name) {
  return {"OPEN cannot change " + s::string(name) + "= of a connected unit",
          IoError::BAD_OPTION};
}

IoStatus recursive() {
  return {"recursive I/O: a function uses the unit of the I/O statement "
          "that calls it", IoError::RECURSIVE};
}

IoStatus bad_unit(s::int64_t number, IoError error = IoError::BAD_UNIT) {
  return {s::to_string(number) + " is no unit number", error};
}

IoStatus unsupported(s::string_view what) {
  return {s::string(what) + " is not supported yet", IoError::UNSUPPORTED};
}

bool is_unit_number(s::int64_t number) {
  return number >= 0 and number <= INT32_MAX;
}

// Why a READ, WRITE or OPEN does not take number, which is none of a unit.
IoStatus not_connected(s::int64_t number) {
  return bad_unit(number, number < 0 and number >= INT32_MIN
                              ? IoError::BAD_OPTION : IoError::BAD_UNIT);
}

// The file of descriptor, away from those of the standard streams: one that
// is closed when the program starts would else have the next file opened.
// -1 after an error, also if descriptor is.
int above_standard(int descriptor) {
  if (descriptor < 0 or descriptor > STDERR_FILENO) return descriptor;
  int moved = ::fcntl(descriptor, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
  int error = errno;
  ::close(descriptor);
  errno = error;
  return moved;
}

// A new file that is gone when it is closed, however the program ends.
int open_scratch() {
  s::string directory = "/tmp";
  for (const char* name : {"TMPDIR", "TMP", "TEMP"})
    if (const char* value = s::getenv(name);
        value != nullptr and *value != '\0') {
      directory = value;
      break;
    }
  s::string path = directory + "/f77iXXXXXX";
  int descriptor = ::mkstemp(path.data());
  if (descriptor < 0) return -1;
  ::unlink(path.c_str());
  descriptor = above_standard(descriptor);
  if (descriptor < 0) return -1;
  ::fcntl(descriptor, F_SETFD, FD_CLOEXEC);
  return descriptor;
}

} // namespace

// ------------------------------------------------------------------
// IoUnit
// ------------------------------------------------------------------

IoStatus IoUnit::settle() {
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

bool IoUnit::begin_read(IoStatus& status) {
  if (mBusy) status = recursive();
  else if (not mReadable)
    status = {"the unit is open for writing only", IoError::BAD_ACTION};
  else if (mOpenRecord)
    status = {"READ after a WRITE that left its record open",
              IoError::BAD_OPTION};
  else if (mMode != Mode::READING)
    status = settle();
  if (status.failed()) return false;
  if (mMode != Mode::READING) {
    s::int64_t offset = mStream->offset();
    // what a pipe has given already stays
    if (offset >= 0) mReader.start(offset);
    mMode = Mode::READING;
  }
  mReader.begin();
  return mBusy = true;
}

void IoUnit::end_read(IoError error) {
  mBusy = false;
  switch (error) {
  case IoError::NONE:
    if (mReader.is_kept()) mReader.split();

  break; case IoError::FORMAT:
    mReader.leave();

  break; case IoError::READ_VALUE: case IoError::READ_OVERFLOW:
  case IoError::END_OF_RECORD:
    mReader.next_record();

  break; default:
    break;
  }
}

bool IoUnit::begin_write(bool stream, IoStatus& status) {
  if (mBusy) status = recursive();
  else if (not mWritable)
    status = {"the unit is open for reading only", IoError::BAD_ACTION};
  else if (mMode != Mode::WRITING)
    status = settle();
  if (status.failed()) return false;
  if (mMode != Mode::WRITING) {
    if (mStream->is_file() and not mStream->truncate(mStream->offset())) {
      status = system_error("cannot end the file");
      return false;
    }
    mMode = Mode::WRITING;
  }
  mReader.set_past_end(false);
  mWriter.open(stream);
  return mBusy = true;
}

bool IoUnit::end_write(bool failed) {
  mBusy = false;
  if (failed) {
    mOpenRecord = mOpenRecord or mWriter.length() != 0;
  } else {
    mOpenRecord = mWriter.is_kept();
    mWriter.end_statement();
  }
  return not mWriter.failed();
}

IoStatus IoUnit::rewind() {
  if (mBusy) return recursive();
  if (mStream->offset() < 0) {
    errno = ESPIPE;
    return system_error("cannot rewind the unit");
  }
  IoStatus status = settle();
  if (status.failed()) return status;
  if (not mStream->seek(0)) return system_error("cannot rewind the unit");
  mReader.set_past_end(false);
  mOpenRecord = false;
  return {};
}

IoStatus IoUnit::backspace() {
  static constexpr s::string_view WHAT = "cannot backspace the unit";
  if (mBusy) return recursive();
  if (mStream->offset() < 0) {
    errno = ESPIPE;
    return system_error(WHAT);
  }
  bool past_end = mReader.is_past_end();
  if (not past_end and mMode == Mode::READING and mReader.backspace())
    return {};
  IoStatus status = settle();
  if (status.failed()) return status;
  if (past_end) {               // before the endfile record
    mReader.set_past_end(false);
    return {};
  }
  char block[4096];
  s::int64_t end = mStream->offset();
  if (end > 0 and not mReadable) {
    errno = EBADF;
    return system_error(WHAT);
  }
  bool last = true;             // the newline before the position is passed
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
    if (last and block[size - 1] == '\n') --size;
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

IoStatus IoUnit::endfile() {
  if (mBusy) return recursive();
  if (mReader.is_past_end())
    return {"ENDFILE on a file that is positioned after its end",
            IoError::OPTION_CONFLICT};
  IoStatus status = settle();
  if (status.failed()) return status;
  if (not mStream->truncate(mStream->offset()))
    return system_error("cannot end the file");
  mReader.set_past_end(true);
  return {};
}

IoStatus IoUnit::seek_end(bool past) {
  IoStatus status = settle();
  if (status.failed()) return status;
  // a pipe is where it is
  if (mStream->is_file() and not mStream->seek_end())
    return system_error("cannot move to the end of the file");
  mReader.set_past_end(past);
  return {};
}

IoStatus IoUnit::close() {
  IoStatus status = finish();
  if (not mStream->close() and not status.failed())
    status = system_error("cannot close the file");
  return status;
}

int IoUnit::get() {
  if (mMode != Mode::READING) {
    mReader.start(s::max<s::int64_t>(mStream->offset(), 0));
    mMode = Mode::READING;
  }
  return mReader.get();
}

// ------------------------------------------------------------------
// UnitTable
// ------------------------------------------------------------------

// What the values of an OPEN's specifiers are: indexes into the words that
// parse() lists, or -1.
struct OpenModes {
  enum : int { OLD, NEW, SCRATCH, REPLACE, UNKNOWN };
  enum : int { SEQUENTIAL, DIRECT, APPEND };
  enum : int { READ, WRITE, READWRITE };
  enum : int { ASIS, REWIND, AT_END };

  IoStatus parse(const UnitSpecs& specs) {
    IoStatus result;
    status = choice(specs, SP::STATUS, "STATUS",
                    {"OLD", "NEW", "SCRATCH", "REPLACE", "UNKNOWN"}, result);
    access = choice(specs, SP::ACCESS, "ACCESS",
                    {"SEQUENTIAL", "DIRECT", "APPEND"}, result);
    form = choice(specs, SP::FORM, "FORM", {"FORMATTED", "UNFORMATTED"},
                  result);
    blank = choice(specs, SP::BLANK, "BLANK", {"NULL", "ZERO"}, result);
    action = choice(specs, SP::ACTION, "ACTION",
                    {"READ", "WRITE", "READWRITE"}, result);
    position = choice(specs, SP::POSITION, "POSITION",
                      {"ASIS", "REWIND", "APPEND"}, result);
    if (not result.failed() and access == APPEND) {
      if (position >= 0 and position != AT_END)
        result = {"ACCESS='APPEND' conflicts with POSITION=",
                  IoError::BAD_OPTION};
      position = AT_END;
    }
    return result;
  }

  int status = -1;
  int access = -1;
  int form = -1;                // 1: UNFORMATTED
  int blank = -1;               // 1: ZERO
  int action = -1;
  int position = -1;
};

namespace {

// Opens the file name; the action becomes the one that is allowed if the
// program names none.
int open_named(const char* name, int status, int& action) {
  int flags = O_CLOEXEC;
  switch (status) {
  case OpenModes::OLD:

  break; case OpenModes::NEW:
    flags |= O_CREAT | O_EXCL;

  break; case OpenModes::REPLACE:
    flags |= O_CREAT | O_TRUNC;

  break; default:
    if (action != OpenModes::READ) flags |= O_CREAT;
  }
  static constexpr int ACCESS[] = {O_RDONLY, O_WRONLY, O_RDWR};
  if (action >= 0)
    return above_standard(::open(name, flags | ACCESS[action], 0666));
  for (int tried : {OpenModes::READWRITE, OpenModes::READ,
                    OpenModes::WRITE}) {
    action = tried;
    int descriptor = ::open(name, flags | ACCESS[tried], 0666);
    if (descriptor >= 0 or
        (errno != EACCES and errno != EPERM and errno != EROFS))
      return above_standard(descriptor);
  }
  return -1;
}

} // namespace

UnitTable::UnitTable(
    s::istream& in,
    s::ostream& out,
    s::ostream& err,
    bool flush_records)
  : mInput(s::make_shared<IoUnit>(s::make_unique<InputStream>(in), true,
                                  false))
{
  // an OPEN with STATUS='UNKNOWN' is an error for these (libgfortran)
  mUnits.emplace(0, s::make_shared<IoUnit>(s::make_unique<OutputStream>(err),
                                           false, true, true));
  mUnits.emplace(5, mInput);
  mUnits.emplace(6, s::make_shared<IoUnit>(s::make_unique<OutputStream>(out),
                                           false, true, flush_records));
  for (auto& [number, unit] : mUnits)
    unit->status = IoUnit::Status::KNOWN;
}

IoUnit* UnitTable::connect_new(s::int64_t number, IoStatus& status) {
  status = is_unit_number(number)
      ? open_file(number, UnitSpecs{}, OpenModes{}) : not_connected(number);
  return status.failed() ? nullptr : find(number);
}

IoStatus UnitTable::open(s::int64_t number, const UnitSpecs& specs) {
  if (not is_unit_number(number)) return not_connected(number);
  IoUnit* unit = find(number);
  if (unit != nullptr and unit->is_busy()) return recursive();
  // a wrong value leaves the unit as it is
  OpenModes modes;
  IoStatus status = modes.parse(specs);
  if (status.failed()) return status;
  if (unit != nullptr) {
    bool same = not specs.has(SP::FILE);
    if (not same and unit->inode != 0) {
      s::string name(trimmed(specs[SP::FILE]));
      struct stat file;
      same = ::stat(name.c_str(), &file) == 0 and
             static_cast<s::uint64_t>(file.st_dev) == unit->device and
             static_cast<s::uint64_t>(file.st_ino) == unit->inode;
    }
    if (same) return reopen(*unit, modes);
    status = disconnect(number);
    if (status.failed()) return status;
  }
  return open_file(number, specs, modes);
}

IoStatus UnitTable::open_file(
    s::int64_t number,
    const UnitSpecs& specs,
    const OpenModes& modes)
{
  if (modes.access == OpenModes::DIRECT)
    return unsupported("direct access");
  if (modes.form == 1) return unsupported("unformatted I/O");
  bool scratch = modes.status == OpenModes::SCRATCH;
  if (scratch and specs.has(SP::FILE))
    return {"a scratch file cannot have a name", IoError::BAD_OPTION};
  s::string name = "fort." + s::to_string(number);
  if (scratch) name.clear();
  else if (specs.has(SP::FILE)) name = trimmed(specs[SP::FILE]);
  name.resize(s::min(name.find('\0'), name.size()));
  int action = modes.action;
  int descriptor = scratch ? open_scratch()
                           : open_named(name.c_str(), modes.status, action);
  s::string what = scratch ? "cannot open a scratch file"
                           : "cannot open the file '" + name + "'";
  if (descriptor < 0) return system_error(what);
  struct stat file;
  bool known = ::fstat(descriptor, &file) == 0;
  auto stream = s::make_unique<FileStream>(
      descriptor, known and S_ISREG(file.st_mode));
  if (known and S_ISDIR(file.st_mode)) {
    errno = EISDIR;
    return system_error(what);
  }
  auto unit = s::make_shared<IoUnit>(s::move(stream),
                                     action != OpenModes::WRITE,
                                     action != OpenModes::READ);
  unit->name = s::move(name);
  if (known) {
    unit->device = static_cast<s::uint64_t>(file.st_dev);
    unit->inode = static_cast<s::uint64_t>(file.st_ino);
  }
  unit->zeros = modes.blank == 1;
  unit->status = scratch ? IoUnit::Status::SCRATCH
      : modes.status < 0 or modes.status == OpenModes::UNKNOWN
          ? IoUnit::Status::UNKNOWN : IoUnit::Status::KNOWN;
  if (modes.position == OpenModes::AT_END) {
    IoStatus status = unit->seek_end();
    if (status.failed()) return status;
  }
  mUnits.insert_or_assign(number, s::move(unit));
  return {};
}

IoStatus UnitTable::reopen(IoUnit& unit, const OpenModes& modes) {
  bool same_status =
      modes.status < 0 or modes.status == OpenModes::OLD or
      (modes.status == OpenModes::UNKNOWN and
       unit.status == IoUnit::Status::UNKNOWN) or
      (modes.status == OpenModes::SCRATCH and
       unit.status == IoUnit::Status::SCRATCH);
  if (not same_status) return no_change("STATUS");
  if (modes.access == OpenModes::DIRECT) return no_change("ACCESS");
  if (modes.form == 1) return no_change("FORM");
  bool reads = modes.action != OpenModes::WRITE;
  bool writes = modes.action != OpenModes::READ;
  if (modes.action >= 0 and
      (reads != unit.is_readable() or writes != unit.is_writable()))
    return no_change("ACTION");
  if (modes.blank >= 0) unit.zeros = modes.blank == 1;
  if (modes.position == OpenModes::REWIND) return unit.rewind();
  if (modes.position == OpenModes::AT_END) return unit.seek_end();
  return {};
}

IoStatus UnitTable::disconnect(s::int64_t number) {
  auto it = mUnits.find(number);
  s::shared_ptr<IoUnit> unit = s::move(it->second);
  mUnits.erase(it);
  mLast = nullptr;
  // PAUSE may still read standard input
  return unit == mInput ? IoStatus{} : unit->close();
}

IoStatus UnitTable::close(s::int64_t number, const UnitSpecs& specs) {
  IoStatus status;
  int kept = choice(specs, SP::STATUS, "STATUS", {"KEEP", "DELETE"}, status);
  if (status.failed()) return status;
  if (not is_unit_number(number)) return bad_unit(number);
  IoUnit* unit = find(number);
  if (unit == nullptr) return {};
  if (unit->is_busy()) return recursive();
  bool scratch = unit->status == IoUnit::Status::SCRATCH;
  s::string name = unit->name;
  status = disconnect(number);
  // it is closed nevertheless (libgfortran)
  if (scratch and kept == 0)
    return {"CLOSE cannot keep a scratch file", IoError::BAD_OPTION};
  if (status.failed() or kept != 1 or scratch) return status;
  if (::unlink(name.c_str()) != 0)
    return system_error("cannot delete the file '" + name + "'");
  return {};
}

IoStatus UnitTable::rewind(s::int64_t number) {
  if (not is_unit_number(number)) return bad_unit(number);
  IoUnit* unit = find(number);
  return unit == nullptr ? IoStatus{} : unit->rewind();
}

IoStatus UnitTable::backspace(s::int64_t number) {
  if (not is_unit_number(number)) return bad_unit(number);
  IoUnit* unit = find(number);
  if (unit == nullptr)
    return {"BACKSPACE of a unit that is not connected", IoError::BAD_UNIT};
  return unit->backspace();
}

IoStatus UnitTable::endfile(s::int64_t number) {
  if (not is_unit_number(number)) return bad_unit(number);
  if (IoUnit* unit = find(number)) return unit->endfile();
  // the file of a new unit keeps its records (libgfortran)
  IoStatus status;
  IoUnit* unit = connect_new(number, status);
  return unit == nullptr ? status : unit->seek_end(true);
}

void UnitTable::flush(s::int64_t number) {
  if (number >= 0) {
    if (IoUnit* unit = find(number)) unit->flush();
    return;
  }
  for (auto& [key, unit] : mUnits)
    unit->flush();
}

const IoStatus& UnitTable::finish() {
  for (auto& [key, unit] : mUnits) {
    IoStatus status = unit->close();
    if (status.failed() and not mFailure.failed()) mFailure = s::move(status);
  }
  return mFailure;
}

} // namespace f77i
