#ifndef F77INTERPRET_INTERP_SYSTEM_CALLS_H
#define F77INTERPRET_INTERP_SYSTEM_CALLS_H

#include <cstdint>

#include <string_view>

#include <alias.h>
#include <native_env.h>

namespace f77i {

// The intrinsics for files, processes, the environment and the program's
// arguments (ADR-058). Those that return a status give 0 or an errno value,
// which IERRNO shows then. Names lose their trailing blanks.

// files
s::int32_t check_access(
    NativeEnv& env,
    s::string_view name,
    s::string_view mode);
s::int32_t change_directory(NativeEnv& env, s::string_view name);
// mode: octal digits or, as of the command chmod, "u=rw,go-w". The status
// is 1 for a mode that is neither, -1 for a file that cannot be changed.
s::int32_t change_mode(
    NativeEnv& env,
    s::string_view name,
    s::string_view mode);
s::int32_t get_directory(NativeEnv& env, Target name);
s::int32_t link_file(NativeEnv& env, s::string_view from, s::string_view to);
s::int32_t link_symbolic(
    NativeEnv& env,
    s::string_view from,
    s::string_view to);
s::int32_t rename_file(
    NativeEnv& env,
    s::string_view from,
    s::string_view to);
s::int32_t unlink_file(NativeEnv& env, s::string_view name);
s::int64_t set_file_mask(s::int64_t mask);
// STAT, LSTAT and FSTAT: 13 numbers
s::int32_t file_status(NativeEnv& env, s::string_view name, Target values);
s::int32_t link_status(NativeEnv& env, s::string_view name, Target values);
s::int32_t unit_status(NativeEnv& env, s::int64_t unit, Target values);

// errors
s::int32_t last_error(NativeEnv& env);
void get_error_text(NativeEnv& env, Target result);
void print_error(NativeEnv& env, s::string_view text);
void print_calls(NativeEnv& env);

// processes, users and signals
s::int32_t send_signal(NativeEnv& env, s::int64_t pid, s::int64_t number);
// SIGNAL and ALARM take the handlers 0, the default action, and 1, none.
// They return the handler and the seconds that were set before, negative
// after an error.
s::int64_t set_signal(NativeEnv& env, s::int64_t number, s::int64_t handler);
s::int32_t set_alarm(NativeEnv& env, s::int64_t seconds, s::int64_t handler);
void wait_seconds(s::int64_t seconds);
s::int32_t host_name(NativeEnv& env, Target name);
void login_name(NativeEnv& env, Target name);
// The status that the system gives, not only the exit status.
s::int32_t run_command(NativeEnv& env, s::string_view command);
void execute_command(
    NativeEnv& env,
    s::string_view command,
    bool wait,
    Target exit_status,
    Target command_status,
    Target message);

// memory: an address, 0 if there is none
s::int64_t allocate_memory(NativeEnv& env, s::int64_t size);
void free_memory(NativeEnv& env, s::int64_t address);

// the program's arguments and the environment
s::int32_t argument_count(NativeEnv& env);
void get_argument(NativeEnv& env, s::int64_t number, Target value);
void get_command(NativeEnv& env, Target command, Target length, Target status);
void get_command_argument(
    NativeEnv& env,
    s::int64_t number,
    Target value,
    Target length,
    Target status);
void get_environment(NativeEnv& env, s::string_view name, Target value);
void get_environment_variable(
    NativeEnv& env,
    s::string_view name,
    Target value,
    Target length,
    Target status,
    bool trim);

// units; one that is not connected has the descriptor -1
s::int32_t unit_descriptor(NativeEnv& env, s::int64_t unit);
bool is_terminal(NativeEnv& env, s::int64_t unit);
s::string_view terminal_name(NativeEnv& env, s::int64_t unit);
void get_terminal_name(NativeEnv& env, s::int64_t unit, Target name);
// The status is 0, or -1 at the end of the file, after an error, and for a
// unit that is not connected.
s::int32_t get_character(NativeEnv& env, s::int64_t unit, Target c);
s::int32_t put_character(NativeEnv& env, s::int64_t unit, s::string_view c);
s::int32_t move_unit(
    NativeEnv& env,
    s::int64_t unit,
    s::int64_t offset,
    s::int64_t whence);
// The offset in the file, negative if there is none.
s::int64_t unit_offset(NativeEnv& env, s::int64_t unit);

} // namespace f77i

#endif // F77INTERPRET_INTERP_SYSTEM_CALLS_H
