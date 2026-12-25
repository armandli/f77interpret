#ifndef F77INTERPRET_INTERP_NATIVE_ENV_H
#define F77INTERPRET_INTERP_NATIVE_ENV_H

#include <cstddef>
#include <cstdint>

#include <span>
#include <string>
#include <string_view>

#include <alias.h>

namespace f77i {

struct SystemState;

// A variable that a native stores in, or reads: count elements of size bytes
// each, or a text of size characters. Without data the argument was omitted.
struct Target {
  // How the last of a Target's three slots says what the others are: the size
  // of an element, 0 for a text; COUNTED if they are the address and the
  // number of elements of a whole array, not a Ref; LEAST for each element
  // that an array must have. The three are 0 for an omitted argument.
  static constexpr s::int64_t COUNTED = 1 << 4;
  static constexpr s::int64_t LEAST = 1 << 5;

  explicit operator bool() const { return data != nullptr; }

  s::int64_t integer(s::int64_t i = 0) const;
  // these change nothing for an omitted argument
  void set_integer(s::int64_t value, s::int64_t i = 0) const;
  void set_integers(s::span<const s::int64_t> values) const;
  // cut off or with blanks after it
  void set_text(s::string_view text) const;

  unsigned char* data = nullptr;
  s::int64_t count = 0;
  s::int64_t size = 0;
};

// What natives need of the one who calls them: the VM, or the compiler for
// constant arguments.
struct NativeEnv {
  static constexpr s::uint64_t RANDOM_START = 123459876;    // of a flag 1

  NativeEnv() = default;
  NativeEnv(const NativeEnv&) = delete;
  NativeEnv& operator=(const NativeEnv&) = delete;
  virtual ~NativeEnv() = default;

  // memory for a character value, until the statement ends
  virtual char* native_text(s::size_t size) = 0;
  // ends the program: the arguments are not valid
  [[noreturn]] virtual void native_error(s::string_view message) = 0;
  // the calls that lead to the statement that runs, a line for each
  virtual s::string native_calls() = 0;

  s::uint64_t random = 1;             // of RAND, IRAND and SRAND
  double last_time[2] = {0, 0};       // user and system time, of DTIME
  // of a program; the compiler has none
  SystemState* system = nullptr;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_NATIVE_ENV_H
