#ifndef F77INTERPRET_INTERP_SIGNAL_QUEUE_H
#define F77INTERPRET_INTERP_SIGNAL_QUEUE_H

#include <csignal>
#include <cstdint>

#include <array>
#include <functional>
#include <optional>

#include <alias.h>

namespace f77i {

// Whether a signal that a procedure handles has come. The system's handler
// does nothing but note it (ADR-062): the VM runs the procedure.
extern volatile s::sig_atomic_t signals_pending;

// What SIGNAL and ALARM have set for the program that runs. Its end takes
// all of it back.
struct SignalQueue {
  // The handlers are 0, the default action, 1, none, and from FIRST_UNIT on
  // the units of the chunk.
  static constexpr s::int64_t FIRST_UNIT = 2;

  struct Caught {
    int number;
    s::int64_t handler;
  };

  // session: Ctrl-C ends it although a handler waits for its turn
  explicit SignalQueue(bool session) : mSession(session) {}
  SignalQueue(const SignalQueue&) = delete;
  SignalQueue& operator=(const SignalQueue&) = delete;
  ~SignalQueue();

  // The program names the unit as a handler.
  void admit(s::int64_t handler) { mHandlers.insert(handler); }
  // Whether SIGNAL may take the value: 0, 1 or one that was admitted.
  bool accepts(s::int64_t handler) const;
  // Returns the handler before, one that is not the program's as an address;
  // nullopt after an error of the system, in errno.
  s::optional<s::int64_t> set(int number, s::int64_t handler);
  // Takes out a signal that has come and whose handler is ready.
  s::optional<Caught> take(const s::function<bool(s::int64_t)>& ready);

  // Runs the handlers of the signals that have come; whether there was one
  // that could run.
  s::function<bool()> run;

private:
  struct Entry {
    struct sigaction before{};    // the program ran
    s::int64_t handler = 0;
    bool changed = false;
  };

  s::array<Entry, NSIG> mEntries{};
  uset<s::int64_t> mHandlers;     // from FIRST_UNIT on
  bool mSession;
};

// Before something waits, if the program has handlers: these run while it
// waits. await_input returns when a read of descriptor does not wait.
void await_input(int descriptor);
// SLEEP, which a signal ends.
void await_seconds(unsigned seconds);

} // namespace f77i

#endif // F77INTERPRET_INTERP_SIGNAL_QUEUE_H
