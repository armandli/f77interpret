#include <unit_table.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>

#include <algorithm>
#include <initializer_list>

#include <byte_stream.h>
#include <arith.h>
#include <direct_unit.h>
#include <marked_unit.h>

namespace f77i {

namespace {

// Whether text is word, which is in upper case, in any case and with blanks
// after it.
bool is_word(s::string_view text, s::string_view word) {
  text = without_blanks(text);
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
              s::string(without_blanks(specs[kind])) + "'",
              IoError::BAD_OPTION};
  return -1;
}

IoStatus no_change(s::string_view name) {
  return {"OPEN cannot change " + s::string(name) + "= of a connected unit",
          IoError::BAD_OPTION};
}

IoStatus bad_unit(s::int64_t number, IoError error = IoError::BAD_UNIT) {
  return {s::to_string(number) + " is no unit number", error};
}

// The name in FILE=
s::string file_name(s::string_view text) {
  text = without_blanks(text);
  return s::string(text.substr(0, text.find('\0')));
}

bool is_file_of(const struct stat& file, const IoUnit& unit) {
  return unit.inode != 0 and
         static_cast<s::uint64_t>(file.st_dev) == unit.device and
         static_cast<s::uint64_t>(file.st_ino) == unit.inode;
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

// What the values of an OPEN's specifiers are: indexes into the words that
// parse() lists, or -1.
struct OpenModes {
  enum : int { OLD, NEW, SCRATCH, REPLACE, UNKNOWN };
  enum : int { SEQUENTIAL, DIRECT, APPEND };
  enum : int { READ, WRITE, READWRITE };
  enum : int { ASIS, REWIND, AT_END };

  // Reads the values; the status is about the first that is none.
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
    recl = specs.recl;
    return result;
  }
  // Whether the values fit together, for a new connection.
  IoStatus check(const UnitSpecs& specs) const;
  static IoStatus blank_conflict() {
    return {"BLANK= is not allowed with FORM='UNFORMATTED'",
            IoError::OPTION_CONFLICT};
  }
  bool is_direct() const { return access == DIRECT; }
  bool is_formatted() const { return form < 0 ? not is_direct() : form == 0; }

  s::optional<s::int64_t> recl;
  int status = -1;
  int access = -1;
  int form = -1;                // 1: UNFORMATTED
  int blank = -1;               // 1: ZERO
  int action = -1;
  int position = -1;
};

IoStatus OpenModes::check(const UnitSpecs& specs) const {
  if (status == SCRATCH and specs.has(SP::FILE))
    return {"a scratch file cannot have a name", IoError::BAD_OPTION};
  if (recl and (*recl <= 0 or *recl > INT32_MAX))
    return {"RECL= cannot be " + s::to_string(*recl), IoError::BAD_OPTION};
  if (is_direct() and specs.has(SP::POSITION))
    return {"POSITION= is not allowed with ACCESS='DIRECT'",
            IoError::BAD_OPTION};
  if (blank >= 0 and not is_formatted()) return blank_conflict();
  if (is_direct() and not recl)
    return {"ACCESS='DIRECT' needs RECL=", IoError::MISSING_OPTION};
  return {};
}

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
    bool flush_records,
    bool session)
  : mInput(s::make_shared<TextUnit>(s::make_unique<InputStream>(in, session),
                                    true, false))
{
  auto add_output = [this](int number, s::ostream& stream, int descriptor,
                           bool each_record) {
    auto unit = s::make_shared<TextUnit>(
        s::make_unique<OutputStream>(stream, descriptor), false, true,
        each_record);
    unit->keep_rest();
    mUnits.emplace(number, s::move(unit));
  };
  // an OPEN with STATUS='UNKNOWN' is an error for these (libgfortran)
  add_output(0, err, STDERR_FILENO, true);
  mUnits.emplace(5, mInput);
  add_output(6, out, STDOUT_FILENO, flush_records);
  mUnits[0]->name = "stderr";
  mUnits[5]->name = "stdin";
  mUnits[6]->name = "stdout";
  for (auto& [number, unit] : mUnits)
    unit->status = IoUnit::Status::KNOWN;
}

s::int64_t Inquiry::number_of(AN kind) const {
  switch (kind) {
  case AN::EXIST:   return exists;
  case AN::OPENED:  return opened;
  case AN::NAMED:   return named;
  case AN::NUMBER:  return number;
  case AN::RECL:    return recl;
  default:          return next_record;
  }
}

s::string_view Inquiry::text_of(AN kind) const {
  switch (kind) {
  case AN::NAME:        return name;
  case AN::ACCESS:      return access;
  case AN::SEQUENTIAL:  return sequential;
  case AN::DIRECT:      return direct;
  case AN::FORM:        return form;
  case AN::FORMATTED:   return formatted;
  case AN::UNFORMATTED: return unformatted;
  case AN::BLANK:       return blank;
  case AN::ACTION:      return action;
  default:              return position;
  }
}

IoUnit* UnitTable::connect_new(
    s::int64_t number,
    bool formatted,
    IoStatus& status)
{
  OpenModes modes;
  modes.form = formatted ? 0 : 1;
  status = is_unit_number(number) ? open_file(number, UnitSpecs{}, modes)
                                  : not_connected(number);
  return status.failed() ? nullptr : find(number);
}

IoStatus UnitTable::open(s::int64_t number, const UnitSpecs& specs) {
  if (not is_unit_number(number)) return not_connected(number);
  IoUnit* unit = find(number);
  if (unit != nullptr and unit->is_busy()) return recursive_use();
  // a wrong value leaves the unit as it is
  OpenModes modes;
  IoStatus status = modes.parse(specs);
  if (status.failed()) return status;
  if (unit != nullptr) {
    bool same = not specs.has(SP::FILE);
    struct stat file;
    if (not same)
      same = ::stat(file_name(specs[SP::FILE]).c_str(), &file) == 0 and
             is_file_of(file, *unit);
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
  IoStatus wrong = modes.check(specs);
  if (wrong.failed()) return wrong;
  bool scratch = modes.status == OpenModes::SCRATCH;
  s::string name = "fort." + s::to_string(number);
  if (scratch) name.clear();
  else if (specs.has(SP::FILE)) name = file_name(specs[SP::FILE]);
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
  bool reads = action != OpenModes::WRITE;
  bool writes = action != OpenModes::READ;
  s::int64_t recl = modes.recl.value_or(IoUnit::NO_RECL);
  s::shared_ptr<IoUnit> unit;
  if (modes.is_direct())
    unit = s::make_shared<DirectUnit>(s::move(stream), reads, writes, recl,
                                      modes.is_formatted());
  else if (modes.is_formatted())
    unit = s::make_shared<TextUnit>(s::move(stream), reads, writes, false,
                                    recl);
  else
    unit = s::make_shared<MarkedUnit>(s::move(stream), reads, writes, recl);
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
    IoStatus status = unit->open_at_end();
    if (status.failed()) return status;
  } else if (modes.position == OpenModes::REWIND) {
    unit->opened_at = IoUnit::Position::REWIND;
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
  if (modes.access >= 0 and modes.is_direct() != unit.is_direct())
    return no_change("ACCESS");
  if (modes.form >= 0 and modes.is_formatted() != unit.is_formatted())
    return no_change("FORM");
  if (modes.recl and *modes.recl != unit.recl()) return no_change("RECL");
  bool reads = modes.action != OpenModes::WRITE;
  bool writes = modes.action != OpenModes::READ;
  if (modes.action >= 0 and
      (reads != unit.is_readable() or writes != unit.is_writable()))
    return no_change("ACTION");
  if (modes.blank >= 0 and not unit.is_formatted())
    return OpenModes::blank_conflict();
  if (modes.blank >= 0) unit.zeros = modes.blank == 1;
  if (unit.is_direct()) return {};
  if (modes.position == OpenModes::REWIND) return unit.rewind();
  if (modes.position == OpenModes::AT_END) return unit.open_at_end();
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
  if (unit->is_busy()) return recursive_use();
  bool scratch = unit->status == IoUnit::Status::SCRATCH;
  // a standard stream has a name, but not that of a file
  s::string name = unit->inode != 0 ? unit->name : "";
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
  // the file of a new unit, which is unformatted, keeps its records, and the
  // unit is at its start (libgfortran)
  IoStatus status;
  IoUnit* unit = connect_new(number, false, status);
  if (unit != nullptr) static_cast<MarkedUnit&>(*unit).set_past_end();
  return status;
}

void UnitTable::describe(IoUnit& unit, Inquiry& inquiry) {
  bool formatted = unit.is_formatted();
  bool direct = unit.is_direct();
  inquiry.opened = true;
  inquiry.named = not unit.name.empty();
  inquiry.name = unit.name;
  inquiry.access = direct ? "DIRECT" : "SEQUENTIAL";
  inquiry.sequential = direct ? "NO" : "YES";
  inquiry.direct = direct ? "YES" : "NO";
  inquiry.form = formatted ? "FORMATTED" : "UNFORMATTED";
  inquiry.formatted = formatted ? "YES" : "NO";
  inquiry.unformatted = formatted ? "NO" : "YES";
  inquiry.recl = unit.recl();
  inquiry.next_record = unit.next_record();
  if (formatted) inquiry.blank = unit.zeros ? "ZERO" : "NULL";
  inquiry.action = not unit.is_writable() ? "READ"
                 : unit.is_readable() ? "READWRITE" : "WRITE";
  if (direct) return;
  switch (unit.position()) {
  case IoUnit::Position::REWIND:
    inquiry.position = "REWIND";

  break; case IoUnit::Position::APPEND:
    inquiry.position = "APPEND";

  break; case IoUnit::Position::ASIS:
    inquiry.position = "ASIS";

  break; default:
    inquiry.position = "UNSPECIFIED";
  }
}

Inquiry UnitTable::inquire(s::int64_t number) {
  Inquiry result;
  result.exists = is_unit_number(number);
  if (IoUnit* unit = find(number)) {
    result.number = number;
    describe(*unit, result);
  }
  return result;
}

Inquiry UnitTable::inquire(s::string_view name) {
  Inquiry result;
  result.named = true;
  result.name = file_name(name);
  result.exists = ::access(result.name.c_str(), F_OK) == 0;
  struct stat file;
  if (::stat(result.name.c_str(), &file) != 0) return result;
  // of several units with the file the lowest
  IoUnit* connected = nullptr;
  for (auto& [number, unit] : mUnits)
    if ((connected == nullptr or number < result.number) and
        is_file_of(file, *unit)) {
      connected = unit.get();
      result.number = number;
    }
  if (connected != nullptr) describe(*connected, result);
  return result;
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
