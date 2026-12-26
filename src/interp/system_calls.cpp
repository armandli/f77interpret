#include <system_calls.h>

#include <pwd.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <string>

#include <arith.h>
#include <io_error.h>
#include <io_unit.h>
#include <system_state.h>

// macOS declares it in no header
extern char** environ;

namespace f77i {

namespace {

// ------------------------------------------------------------------
// names and statuses
// ------------------------------------------------------------------

// for the system, without trailing blanks
s::string system_name(s::string_view text) {
  return s::string(without_blanks(text));
}

// what the system returned as a status
s::int32_t status_of(NativeEnv& env, int result) {
  if (result == 0) return 0;
  int error = errno;
  env.system->note_error(error);
  return error;
}

s::int32_t store_status(
    NativeEnv& env,
    int result,
    const struct stat& file,
    const Target& values)
{
  if (result != 0) return status_of(env, result);
#ifdef __APPLE__
  auto [accessed, modified, changed] = s::array{
      file.st_atimespec.tv_sec, file.st_mtimespec.tv_sec,
      file.st_ctimespec.tv_sec};
#else
  auto [accessed, modified, changed] = s::array{
      file.st_atim.tv_sec, file.st_mtim.tv_sec, file.st_ctim.tv_sec};
#endif
  const s::int64_t numbers[] = {
    static_cast<s::int64_t>(file.st_dev), static_cast<s::int64_t>(file.st_ino),
    file.st_mode, file.st_nlink, file.st_uid, file.st_gid,
    static_cast<s::int64_t>(file.st_rdev), file.st_size, accessed, modified,
    changed, file.st_blksize, file.st_blocks,
  };
  values.set_integers(numbers);
  return 0;
}

// ------------------------------------------------------------------
// the modes of CHMOD
// ------------------------------------------------------------------

// one bit for each of the user, the group and the others
constexpr mode_t EXECUTE = S_IXUSR | S_IXGRP | S_IXOTH;
constexpr mode_t PERMISSIONS = S_IRWXU | S_IRWXG | S_IRWXO;

s::optional<mode_t> octal_mode(s::string_view text) {
  if (text.empty() or
      text.find_first_not_of("01234567") != s::string_view::npos)
    return s::nullopt;
  mode_t mode = 0;
  for (char c : text)
    mode = (mode << 3 | static_cast<mode_t>(c - '0')) & 07777;
  return mode;
}

// Changes the mode of a file as a list of "ugo+rwx" says, each of its parts
// after the one before.
struct ModeEditor {
  ModeEditor(s::string_view text, mode_t file)
    : mText(text), mMode(file & 07777), mDirectory(S_ISDIR(file))
  {
    // there is no other way to read it
    mMask = ::umask(0);
    ::umask(mMask);
  }

  s::optional<mode_t> edit() {
    do {
      if (not edit_part()) return s::nullopt;
      // a comma may be the last character
    } while (skip(',') and not mText.empty());
    return mText.empty() ? s::optional(mMode) : s::nullopt;
  }

private:
  // "ugo+r-w" or "+rw=x"
  bool edit_part() {
    mWho = 0;
    for (; not mText.empty(); mText.remove_prefix(1)) {
      if (mText[0] == 'u') mWho |= S_IRWXU;
      else if (mText[0] == 'g') mWho |= S_IRWXG;
      else if (mText[0] == 'o') mWho |= S_IRWXO;
      else if (mText[0] == 'a') mWho |= PERMISSIONS;
      else break;
    }
    // without a letter for all, but not what the file mode mask forbids
    mAllowed = mWho == 0 ? PERMISSIONS & ~mMask : mWho;
    if (mWho == 0) mWho = PERMISSIONS;
    bool changed = false;
    while (not mText.empty() and
           s::string_view("+-=").find(mText[0]) != s::string_view::npos) {
      char change = mText[0];
      mText.remove_prefix(1);
      apply(change, read_bits());
      changed = true;
    }
    return changed;
  }

  // the bits for "rwxXst" or for one of "ugo", a copy of what these have
  mode_t read_bits() {
    if (skip('u')) return EXECUTE * (mMode >> 6 & 7);
    if (skip('g')) return EXECUTE * (mMode >> 3 & 7);
    if (skip('o')) return EXECUTE * (mMode & 7);
    bool executable = mDirectory or (mMode & EXECUTE) != 0;
    mode_t bits = 0;
    for (;;) {
      if (skip('r')) bits |= EXECUTE * 4;
      else if (skip('w')) bits |= EXECUTE * 2;
      else if (skip('x')) bits |= EXECUTE;
      else if (skip('X')) bits |= executable ? EXECUTE : 0;
      else if (skip('s')) bits |= S_ISUID | S_ISGID;
      else if (skip('t')) bits |= S_ISVTX;
      else return bits;
    }
  }

  void apply(char change, mode_t bits) {
    // whose program the file runs as
    mode_t owners = ((mWho & S_IRWXU) != 0 ? S_ISUID : 0) |
                    ((mWho & S_IRWXG) != 0 ? S_ISGID : 0);
    mode_t sticky = mDirectory ? S_ISVTX : 0;
    bits &= mAllowed | owners | sticky;
    if (change == '=') mMode &= ~(mWho | owners);
    if (change == '-') mMode &= ~bits;
    else mMode |= bits;
  }

  bool skip(char c) {
    if (not mText.starts_with(c)) return false;
    mText.remove_prefix(1);
    return true;
  }

  s::string_view mText;
  mode_t mMode;
  mode_t mMask = 0;
  mode_t mWho = 0;              // the permissions of those it is about
  mode_t mAllowed = 0;          // and which of them may change
  bool mDirectory;
};

// ------------------------------------------------------------------
// commands and signals
// ------------------------------------------------------------------

// CMDSTAT= of EXECUTE_COMMAND_LINE (libgfortran)
enum class CS : int { DONE = 0, NO_CHILD = 1, NO_STATUS = 2, INVALID = 3 };

s::string_view message_of(CS status) {
  switch (status) {
  case CS::NO_CHILD:
    return "Could not execute child process";

  case CS::NO_STATUS:
    return "Termination status of the command-language interpreter cannot be "
           "obtained";

  case CS::INVALID:
    return "Invalid command line";

  default:
    return {};
  }
}

// forgets the children that have ended
void collect_children(SystemState& system) {
  s::erase_if(system.children, [](pid_t child) {
    return ::waitpid(child, nullptr, WNOHANG) != 0;
  });
}

CS start_command(SystemState& system, const s::string& command) {
  char shell[] = "/bin/sh";
  char option[] = "-c";
  s::string text = command;
  char* words[] = {shell, option, text.data(), nullptr};
  pid_t child = 0;
  int error = ::posix_spawn(&child, shell, nullptr, nullptr, words, environ);
  if (error != 0) {
    system.note_error(error);
    return CS::NO_CHILD;
  }
  system.children.push_back(child);
  return CS::DONE;
}

// The system's status of a command that is run to its end; negative if there
// is none. What the program has written so far is before its output.
int complete_command(NativeEnv& env, const s::string& command) {
  env.system->files.flush(-1);
  errno = 0;
  int status = s::system(command.c_str());
  if (status == -1) env.system->note_error(errno);
  return status;
}

// Sets the handler of a signal and returns the one before, -1 after an error.
s::int64_t set_handler(
    NativeEnv& env,
    s::string_view intrinsic,
    int number,
    s::int64_t handler)
{
  if (not env.system->signals.accepts(handler))
    env.native_error("the handler of " + s::string(intrinsic) +
                     " must be a procedure, 0, the default action, 1, to "
                     "ignore the signal, or what SIGNAL has returned, not " +
                     s::to_string(handler));
  s::optional<s::int64_t> before = env.system->signals.set(number, handler);
  if (not before) env.system->note_error(errno);
  return before.value_or(-1);
}

// ------------------------------------------------------------------
// texts for variables
// ------------------------------------------------------------------

// VALUE=, LENGTH= and STATUS= of the subroutines that return a text;
// missing: the status if there is none
void store_text(
    s::optional<s::string_view> text,
    int missing,
    const Target& value,
    const Target& length,
    const Target& status)
{
  value.set_text(text.value_or(""));
  auto size = static_cast<s::int64_t>(text.value_or("").size());
  length.set_integer(size);
  bool cut = value and size > value.size;
  status.set_integer(not text ? missing : cut ? -1 : 0);
}

s::optional<s::string_view> argument(NativeEnv& env, s::int64_t number) {
  const s::vector<s::string>& all = env.system->arguments;
  if (number < 0 or number >= static_cast<s::int64_t>(all.size()))
    return s::nullopt;
  return all[static_cast<s::size_t>(number)];
}

// of GET_COMMAND_ARGUMENT for a number that is wrong, and for a VALUE=
// without characters
constexpr int NO_ARGUMENT = 42;

s::int32_t int_of(s::int64_t value) {
  return static_cast<s::int32_t>(
      s::clamp<s::int64_t>(value, INT32_MIN, INT32_MAX));
}

IoUnit* unit_of(NativeEnv& env, s::int64_t number) {
  return env.system->files.find(number);
}

// The unit, for an operation that must not be within an I/O statement on it.
IoUnit* free_unit(NativeEnv& env, s::int64_t number) {
  IoUnit* unit = unit_of(env, number);
  if (unit != nullptr and unit->is_busy())
    env.native_error(recursive_use().message);
  return unit;
}

} // namespace

// ------------------------------------------------------------------
// files
// ------------------------------------------------------------------

s::int32_t check_access(
    NativeEnv& env,
    s::string_view name,
    s::string_view mode)
{
  int wanted = F_OK;
  for (char c : mode) {
    if (c == ' ') continue;
    if (c == 'r' or c == 'R') wanted |= R_OK;
    else if (c == 'w' or c == 'W') wanted |= W_OK;
    else if (c == 'x' or c == 'X') wanted |= X_OK;
    else return -1;
  }
  return status_of(env, ::access(system_name(name).c_str(), wanted));
}

s::int32_t change_directory(NativeEnv& env, s::string_view name) {
  return status_of(env, ::chdir(system_name(name).c_str()));
}

s::int32_t change_mode(
    NativeEnv& env,
    s::string_view name,
    s::string_view mode)
{
  s::string file = system_name(name);
  s::string_view text = without_blanks(mode);
  if (text.empty()) return 1;
  s::optional<mode_t> changed = octal_mode(text);
  if (not changed) {
    struct stat status = {};
    int found = ::stat(file.c_str(), &status);
    if (found != 0) env.system->note_error(errno);
    changed = ModeEditor(text, status.st_mode).edit();
    if (not changed) return 1;
    if (found != 0) return -1;
  }
  if (::chmod(file.c_str(), *changed) == 0) return 0;
  env.system->note_error(errno);
  return -1;
}

s::int32_t get_directory(NativeEnv& env, Target name) {
  s::unique_ptr<char, SystemState::Free> path(::getcwd(nullptr, 0));
  s::string_view text = path != nullptr ? path.get() : "";
  bool fits = static_cast<s::int64_t>(text.size()) <= name.size;
  name.set_text(fits ? text : "");
  if (path == nullptr) return status_of(env, -1);
  if (fits) return 0;
  int error = name.size == 0 ? EINVAL : ERANGE;
  env.system->note_error(error);
  return error;
}

s::int32_t link_file(NativeEnv& env, s::string_view from, s::string_view to) {
  return status_of(env, ::link(system_name(from).c_str(),
                               system_name(to).c_str()));
}

s::int32_t link_symbolic(
    NativeEnv& env,
    s::string_view from,
    s::string_view to)
{
  return status_of(env, ::symlink(system_name(from).c_str(),
                                  system_name(to).c_str()));
}

s::int32_t rename_file(
    NativeEnv& env,
    s::string_view from,
    s::string_view to)
{
  return status_of(env, ::rename(system_name(from).c_str(),
                                 system_name(to).c_str()));
}

s::int32_t unlink_file(NativeEnv& env, s::string_view name) {
  return status_of(env, ::unlink(system_name(name).c_str()));
}

s::int64_t set_file_mask(s::int64_t mask) {
  return ::umask(static_cast<mode_t>(mask & 07777));
}

s::int32_t file_status(NativeEnv& env, s::string_view name, Target values) {
  struct stat file;
  int result = ::stat(system_name(name).c_str(), &file);
  return store_status(env, result, file, values);
}

s::int32_t link_status(NativeEnv& env, s::string_view name, Target values) {
  struct stat file;
  int result = ::lstat(system_name(name).c_str(), &file);
  return store_status(env, result, file, values);
}

s::int32_t unit_status(NativeEnv& env, s::int64_t unit, Target values) {
  struct stat file;
  int result = ::fstat(unit_descriptor(env, unit), &file);
  return store_status(env, result, file, values);
}

// ------------------------------------------------------------------
// errors
// ------------------------------------------------------------------

s::int32_t last_error(NativeEnv& env) { return env.system->error; }

void get_error_text(NativeEnv& env, Target result) {
  s::string_view text = s::strerror(env.system->error);
  // libgfortran: the last character stays blank
  auto room = static_cast<s::size_t>(result.size);
  if (text.size() >= room and room != 0) text = text.substr(0, room - 1);
  result.set_text(text);
}

void print_error(NativeEnv& env, s::string_view text) {
  text = without_blanks(text);
  s::ostream& err = env.system->err;
  if (not text.empty()) err << text << ": ";
  err << s::strerror(env.system->error) << "\n" << s::flush;
}

void print_calls(NativeEnv& env) {
  env.system->err << env.native_calls() << s::flush;
}

// ------------------------------------------------------------------
// processes, users and signals
// ------------------------------------------------------------------

s::int32_t send_signal(NativeEnv& env, s::int64_t pid, s::int64_t number) {
  // cut to an int it would be another process, or a group of them
  if (pid != int_of(pid)) {
    env.system->note_error(ESRCH);
    return ESRCH;
  }
  return status_of(env, ::kill(static_cast<pid_t>(pid), int_of(number)));
}

s::int64_t set_signal(NativeEnv& env, s::int64_t number, s::int64_t handler) {
  return set_handler(env, "SIGNAL", int_of(number), handler);
}

s::int32_t set_alarm(NativeEnv& env, s::int64_t seconds, s::int64_t handler) {
  if (seconds < 0) return -1;
  if (set_handler(env, "ALARM", SIGALRM, handler) == -1) return -1;
  return static_cast<s::int32_t>(
      ::alarm(static_cast<unsigned>(int_of(seconds))));
}

void wait_seconds(s::int64_t seconds) {
  if (seconds > 0) await_seconds(static_cast<unsigned>(int_of(seconds)));
}

s::int32_t host_name(NativeEnv& env, Target name) {
  char text[256] = {};
  int result = ::gethostname(text, sizeof text - 1);
  name.set_text(text);
  return status_of(env, result);
}

void login_name(NativeEnv&, Target name) {
  // that of the effective user (libgfortran), not of the terminal's session
  s::array<char, 4096> room = {};
  struct passwd entry = {};
  struct passwd* found = nullptr;
  ::getpwuid_r(::geteuid(), &entry, room.data(), room.size(), &found);
  name.set_text(found != nullptr ? found->pw_name : "");
}

s::int32_t run_command(NativeEnv& env, s::string_view command) {
  return complete_command(env, system_name(command));
}

void execute_command(
    NativeEnv& env,
    s::string_view command,
    bool wait,
    Target exit_status,
    Target command_status,
    Target message)
{
  s::string text = system_name(command);
  collect_children(*env.system);
  auto status = CS::DONE;
  if (wait) {
    int result = complete_command(env, text);
    if (result == -1) {
      status = CS::NO_STATUS;
    } else {
      int code = WIFSIGNALED(result) ? WTERMSIG(result) : WEXITSTATUS(result);
      exit_status.set_integer(code);
      // of the shell: the command is not found, or no program
      bool invalid = WIFEXITED(result) and (code == 126 or code == 127);
      if (invalid) status = CS::INVALID;
    }
  } else {
    env.system->files.flush(-1);
    status = start_command(*env.system, text);
  }
  if (status != CS::DONE) {
    if (not command_status)
      env.native_error("EXECUTE_COMMAND_LINE: " +
                       s::string(message_of(status)));
    message.set_text(message_of(status));
  }
  command_status.set_integer(static_cast<int>(status));
}

// ------------------------------------------------------------------
// memory
// ------------------------------------------------------------------

s::int64_t allocate_memory(NativeEnv& env, s::int64_t size) {
  // more than any program can use
  static constexpr s::int64_t MOST = s::int64_t{1} << 40;
  if (size < 0 or size > MOST) return 0;
  s::unique_ptr<void, SystemState::Free> block(
      s::malloc(static_cast<s::size_t>(s::max<s::int64_t>(size, 1))));
  if (block == nullptr) return 0;
  auto address = static_cast<s::int64_t>(
      reinterpret_cast<s::intptr_t>(block.get()));
  env.system->blocks.emplace(address, s::move(block));
  return address;
}

void free_memory(NativeEnv& env, s::int64_t address) {
  if (address != 0 and env.system->blocks.erase(address) == 0)
    env.native_error("FREE of an address that MALLOC did not give, or that "
                     "is free already");
}

// ------------------------------------------------------------------
// the program's arguments and the environment
// ------------------------------------------------------------------

s::int32_t argument_count(NativeEnv& env) {
  auto count = static_cast<s::int32_t>(env.system->arguments.size());
  return s::max(count - 1, 0);
}

void get_argument(NativeEnv& env, s::int64_t number, Target value) {
  value.set_text(argument(env, number).value_or(""));
}

void get_command(
    NativeEnv& env,
    Target command,
    Target length,
    Target status)
{
  s::string text;
  for (const s::string& word : env.system->arguments)
    text += (text.empty() ? "" : " ") + word;
  store_text(text, NO_ARGUMENT, command, length, status);
  if (command and command.size == 0) status.set_integer(NO_ARGUMENT);
}

void get_command_argument(
    NativeEnv& env,
    s::int64_t number,
    Target value,
    Target length,
    Target status)
{
  store_text(argument(env, number), NO_ARGUMENT, value, length, status);
  if (value and value.size == 0) status.set_integer(NO_ARGUMENT);
}

void get_environment(NativeEnv& env, s::string_view name, Target value) {
  if (name.empty() or value.size == 0)
    env.native_error("GETENV with a text without characters");
  const char* text = s::getenv(system_name(name).c_str());
  value.set_text(text != nullptr ? text : "");
}

void get_environment_variable(
    NativeEnv& env,
    s::string_view name,
    Target value,
    Target length,
    Target status,
    bool trim)
{
  static constexpr int NOT_SET = 1;
  if (name.empty())
    env.native_error("GET_ENVIRONMENT_VARIABLE with a name without "
                     "characters");
  const char* text = s::getenv(trim ? system_name(name).c_str()
                                    : s::string(name).c_str());
  auto found = text != nullptr ? s::optional<s::string_view>(text)
                               : s::nullopt;
  store_text(found, NOT_SET, value, length, status);
}

// ------------------------------------------------------------------
// units
// ------------------------------------------------------------------

s::int32_t unit_descriptor(NativeEnv& env, s::int64_t unit) {
  const IoUnit* connected = unit_of(env, unit);
  return connected == nullptr ? -1 : connected->descriptor();
}

bool is_terminal(NativeEnv& env, s::int64_t unit) {
  return ::isatty(unit_descriptor(env, unit)) != 0;
}

s::string_view terminal_name(NativeEnv& env, s::int64_t unit) {
  const char* name = is_terminal(env, unit)
      ? ::ttyname(unit_descriptor(env, unit)) : nullptr;
  s::string_view text = name != nullptr ? name : "";
  char* to = env.native_text(text.size());
  s::memcpy(to, text.data(), text.size());
  return {to, text.size()};
}

void get_terminal_name(NativeEnv& env, s::int64_t unit, Target name) {
  name.set_text(terminal_name(env, unit));
}

s::int32_t get_character(NativeEnv& env, s::int64_t unit, Target c) {
  IoUnit* connected = free_unit(env, unit);
  if (connected == nullptr) return -1;
  int character = connected->read_character();
  auto text = static_cast<char>(character);
  c.set_text(character < 0 ? s::string_view() : s::string_view(&text, 1));
  return character < 0 ? -1 : 0;
}

s::int32_t put_character(NativeEnv& env, s::int64_t unit, s::string_view c) {
  IoUnit* connected = free_unit(env, unit);
  if (connected == nullptr) return -1;
  return c.empty() or connected->write_character(c.front()) ? 0 : -1;
}

s::int32_t move_unit(
    NativeEnv& env,
    s::int64_t unit,
    s::int64_t offset,
    s::int64_t whence)
{
  IoUnit* connected = free_unit(env, unit);
  if (connected == nullptr or whence < 0 or whence > 2) return -1;
  return connected->seek(offset, static_cast<IoUnit::Whence>(whence)) ? 0
                                                                      : -1;
}

s::int64_t unit_offset(NativeEnv& env, s::int64_t unit) {
  IoUnit* connected = unit_of(env, unit);
  return connected == nullptr ? -1 : connected->tell();
}

} // namespace f77i
