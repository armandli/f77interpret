#ifndef F77INTERPRET_INTERP_SYSTEM_STATE_H
#define F77INTERPRET_INTERP_SYSTEM_STATE_H

#include <sys/types.h>

#include <cstdint>
#include <cstdlib>

#include <memory>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include <alias.h>
#include <random_state.h>
#include <signal_queue.h>
#include <unit_table.h>

namespace f77i {

// What the intrinsics of ADR-058 use of a program that runs. It stays from
// block to block of a session.
struct SystemState {
  struct Free {
    void operator()(void* p) const { s::free(p); }
  };

  // arguments: that of number 0 is the name of the program
  SystemState(
      UnitTable& files,
      s::ostream& err,
      s::vector<s::string> arguments,
      bool session)
    : files(files), err(err), arguments(s::move(arguments)),
      signals(session) {}

  // number: an errno value, or 0 for no error, which IERRNO does not see
  void note_error(int number) {
    if (number != 0) error = number;
  }

  UnitTable& files;
  s::ostream& err;
  s::vector<s::string> arguments;
  // of MALLOC, by address: FREE takes no others
  umap<s::int64_t, s::unique_ptr<void, Free>> blocks;
  s::vector<pid_t> children;    // that nothing has waited for
  RandomState generator;
  SignalQueue signals;
  int error = 0;                // the last one of the system (IERRNO)
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_SYSTEM_STATE_H
