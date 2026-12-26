#include <signal_queue.h>

#include <sys/select.h>
#include <unistd.h>

#include <cerrno>
#include <ctime>

#include <chrono>
#include <utility>

namespace f77i {

volatile s::sig_atomic_t signals_pending = 0;

namespace {

volatile s::sig_atomic_t pending[NSIG];
// Whether one has come since the last look at pending. signals_pending does
// not tell: it stays set while the handler of one is active.
volatile s::sig_atomic_t arrived = 0;
volatile s::sig_atomic_t interactive = 0;

// the program's that runs, once it has a procedure as a handler: the actions
// for signals are those of the process
SignalQueue* current = nullptr;

bool is_fault(int number) {
  return number == SIGSEGV or number == SIGBUS or number == SIGFPE or
         number == SIGILL or number == SIGTRAP;
}

// Nothing here may do more than this: the program can be anywhere, in malloc
// as well. A fault of the interpreter itself comes again at once, and Ctrl-C
// must end a session that is in a loop without polls.
extern "C" void note_signal(int number) {
  if (pending[number] != 0 and
      (is_fault(number) or (number == SIGINT and interactive != 0))) {
    ::signal(number, SIG_DFL);
    ::raise(number);
    return;
  }
  pending[number] = 1;
  signals_pending = 1;
  arrived = 1;
}

// Runs the handlers of the signals that have come; whether there was one.
bool run_pending() {
  arrived = 0;
  return signals_pending != 0 and current->run();
}

// Waits for input, or without a descriptor for the time. False if a signal
// ended it, or has come since run_pending.
//
// Between run_pending and this no signal is lost, wherever it comes:
// - before run_pending clears arrived: it is in pending then, which
//   run_pending looks at after that;
// - from there to SIG_BLOCK, also while or after the handlers run: arrived is
//   set, so there is no wait. If its handler has run already, that is one look
//   too many. A handler that waits itself clears arrived for this wait, too,
//   but SignalQueue::take looks again after each handler;
// - from SIG_BLOCK on: the system keeps it for pselect, which takes the signals
//   and begins to wait in one step.
// A signal whose handler is active stays in pending and does not end the wait
// a second time, since arrived is clear by then. The handler runs again as
// soon as it returns: from take if a signal has called it, else at the next
// POLL. So does one that comes to the prompt of a session, in the next block.
bool wait(int descriptor, const timespec* time) {
  sigset_t all;
  sigset_t before;
  sigfillset(&all);
  ::pthread_sigmask(SIG_BLOCK, &all, &before);
  if (arrived != 0) {
    ::pthread_sigmask(SIG_SETMASK, &before, nullptr);
    return false;
  }
  fd_set inputs;
  FD_ZERO(&inputs);
  if (descriptor >= 0) FD_SET(descriptor, &inputs);
  int count = ::pselect(descriptor + 1, &inputs, nullptr, nullptr, time,
                        &before);
  bool interrupted = count < 0 and errno == EINTR;
  ::pthread_sigmask(SIG_SETMASK, &before, nullptr);
  return not interrupted;
}

} // namespace

SignalQueue::~SignalQueue() {
  if (mEntries[SIGALRM].changed) ::alarm(0);
  for (int i = 1; i < NSIG; ++i)
    if (mEntries[static_cast<s::size_t>(i)].changed)
      ::sigaction(i, &mEntries[static_cast<s::size_t>(i)].before, nullptr);
  if (current != this) return;
  current = nullptr;
  interactive = 0;
  signals_pending = 0;
  arrived = 0;
  for (volatile s::sig_atomic_t& signal : pending)
    signal = 0;
}

bool SignalQueue::accepts(s::int64_t handler) const {
  return handler == 0 or handler == 1 or mHandlers.contains(handler);
}

s::optional<s::int64_t> SignalQueue::set(int number, s::int64_t handler) {
  struct sigaction action{};
  // reads and writes go on after it: only await_input is interrupted
  action.sa_flags = SA_RESTART;
  sigemptyset(&action.sa_mask);
  action.sa_handler = handler == 0 ? SIG_DFL
                    : handler == 1 ? SIG_IGN : note_signal;
  if (handler >= FIRST_UNIT) {
    current = this;
    interactive = mSession ? 1 : 0;
  }
  struct sigaction before{};
  if (::sigaction(number, &action, &before) != 0) return s::nullopt;
  Entry& entry = mEntries[static_cast<s::size_t>(number)];
  if (not entry.changed) entry.before = before;
  entry.changed = true;
  s::int64_t old = s::exchange(entry.handler, handler);
  if (handler < FIRST_UNIT) pending[number] = 0;
  return before.sa_handler == note_signal ? old
      : static_cast<s::int64_t>(
            reinterpret_cast<s::intptr_t>(before.sa_handler));
}

s::optional<SignalQueue::Caught> SignalQueue::take(
    const s::function<bool(s::int64_t)>& ready)
{
  // before the search: one that comes during it is found by the next
  signals_pending = 0;
  s::optional<Caught> caught;
  for (int i = 1; i < NSIG; ++i) {
    if (pending[i] == 0) continue;
    s::int64_t handler = mEntries[static_cast<s::size_t>(i)].handler;
    if (caught or not ready(handler)) {
      signals_pending = 1;
      continue;
    }
    pending[i] = 0;
    caught = Caught{i, handler};
  }
  return caught;
}

void await_input(int descriptor) {
  if (current == nullptr or descriptor < 0 or descriptor >= FD_SETSIZE) return;
  do run_pending();
  while (not wait(descriptor, nullptr));
}

void await_seconds(unsigned seconds) {
  if (current == nullptr) {
    ::sleep(seconds);
    return;
  }
  using Clock = s::chrono::steady_clock;
  run_pending();
  Clock::time_point end = Clock::now() + s::chrono::seconds(seconds);
  // only a signal whose handler runs ends it
  do {
    auto left = s::chrono::duration_cast<s::chrono::nanoseconds>(
        end - Clock::now()).count();
    if (left <= 0) return;
    timespec time{};
    time.tv_sec = static_cast<time_t>(left / 1'000'000'000);
    time.tv_nsec = static_cast<long>(left % 1'000'000'000);
    if (wait(-1, &time)) return;
  } while (not run_pending());
}

} // namespace f77i
