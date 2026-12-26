#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <csignal>
#include <ctime>

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <interp_fixture.h>
#include <temp_directory.h>

// Intrinsics that use the state of the program and the system (ADR-058). What
// gfortran prints is in test/programs (system_*, dates, random_numbers,
// unit_characters); here are the errors and what differs from gfortran.

// What await_input and await_seconds do between their last look at the signals
// and the wait (signal_queue.cpp): the library is linked with this one, and
// before_block is called with the number of the wait, from 1, when signals are
// about to be blocked, after_block when they are.
namespace {

std::function<void(int)> before_block;
std::function<void(int)> after_block;
int waits = 0;

} // namespace

extern "C" int pthread_sigmask(
    int how,
    const sigset_t* set,
    sigset_t* old)
{
  bool blocks = how == SIG_BLOCK;
  if (blocks) ++waits;
  if (blocks and before_block) before_block(waits);
  // not sigprocmask, which on macOS is for all threads
  static auto real = reinterpret_cast<decltype(&::pthread_sigmask)>(
      ::dlsym(RTLD_NEXT, "pthread_sigmask"));
  int result = real(how, set, old);
  if (blocks and after_block) after_block(waits);
  return result;
}

namespace f77i {

using interp_test::disassembly;
using interp_test::Result;
using interp_test::run;
using parser_test::source;

namespace {

struct System : interp_test::FileTest {};

struct ErrorCase {
  std::initializer_list<std::string> lines;
  const char* error;
};

void expect_errors(std::initializer_list<ErrorCase> cases, int status) {
  for (const ErrorCase& c : cases) {
    Result r = run(c.lines);
    EXPECT_EQ(r.error, c.error);
    EXPECT_EQ(r.status, status);
  }
}

Result run_with(
    std::initializer_list<std::string> lines,
    const std::string& input,
    std::vector<std::string> arguments = {})
{
  return run(source(lines), input,
             VMOptions{.arguments = std::move(arguments)});
}

} // namespace

TEST_F(System, ArgumentsOfSubroutines) {
  expect_errors({
      {{"CALL GETARG(1)", "END"},
       "line 1: the argument 'VALUE' of 'GETARG' is missing"},
      {{"CALL RANDOM_SEED(1)", "END"},
       "line 1: argument 1 of 'RANDOM_SEED' must be a variable"},
      {{"CALL GETCWD('A')", "END"},
       "line 1: argument 1 of 'GETCWD' must be a variable"},
      {{"DIMENSION IA(7)", "CALL RANDOM_SEED(GET=IA)", "END"},
       "line 2: argument 3 of 'RANDOM_SEED' must have at least 8 elements"},
      {{"DIMENSION IA(2, 8)", "CALL RANDOM_SEED(GET=IA)", "END"},
       "line 2: argument 3 of 'RANDOM_SEED' must have one dimension"},
      {{"CALL RANDOM_SEED(PUT=I)", "END"},
       "line 1: argument 2 of 'RANDOM_SEED' must be an array"},
      {{"CALL RANDOM_SEED(PUT=3)", "END"},
       "line 1: argument 2 of 'RANDOM_SEED' must be an array"},
      {{"DIMENSION IA(7)", "CALL RANDOM_SEED(PUT=IA+1)", "END"},
       "line 2: argument 2 of 'RANDOM_SEED' must have at least 8 elements"},
      {{"DIMENSION IA(2, 8)", "CALL RANDOM_SEED(PUT=IA+1)", "END"},
       "line 2: argument 2 of 'RANDOM_SEED' must have one dimension"},
      {{"CALL RANDOM_SEED(PUT=[(I*1_8, I=1,8)])", "END"},
       "line 1: argument 2 of 'RANDOM_SEED' must be INTEGER*4, not INTEGER*8"},
      {{"DIMENSION IA(8)", "CALL RANDOM_SEED(GET=IA+1)", "END"},
       "line 2: argument 3 of 'RANDOM_SEED' must be a variable"},
      {{"DIMENSION IA(3)", "CALL SLEEP(IA)", "END"},
       "line 2: argument 1 of 'SLEEP' must not be an array"},
      {{"CALL RANDOM_NUMBER(I)", "END"},
       "line 1: argument 1 of 'RANDOM_NUMBER' must be REAL*4 or *8, not "
       "INTEGER"},
      {{"CALL GETCWD(*9)", "9     END"},
       "line 1: argument 1 of 'GETCWD' must not be a label"},
      {{"EXTERNAL H", "CALL SIGNAL(30, H)", "END"},
       "line 2: the procedure 'H' is not defined in the file"},
      {{"CALL SIGNAL(30, X)", "END"},
       "line 1: argument 2 of 'SIGNAL' must be INTEGER, not REAL"},
      {{"CALL CO_SUM(X)", "END"},
       "line 1: the intrinsic subroutine 'CO_SUM' is for ALLOCATABLE arrays "
       "or coarrays, which FORTRAN 77 does not have"},
      {{"PRINT *, OUT_OF_RANGE(1, 1_1, .TRUE.)", "END"},
       "line 1: argument 3 of OUT_OF_RANGE is only for a REAL value and an "
       "INTEGER type"},
  }, 1);
}

TEST_F(System, RuntimeErrors) {
  expect_errors({
      {{"I = SIGNAL(30, 2)", "END"},
       "line 1: the handler of SIGNAL must be a procedure, 0, the default "
       "action, 1, to ignore the signal, or what SIGNAL has returned, not 2"},
      {{"CALL ALARM(5, -1)", "END"},
       "line 1: the handler of ALARM must be a procedure, 0, the default "
       "action, 1, to ignore the signal, or what SIGNAL has returned, not -1"},
      {{"CALL FREE(12345_8)", "END"},
       "line 1: FREE of an address that MALLOC did not give, or that is free "
       "already"},
      {{"CALL EXECUTE_COMMAND_LINE('exit 127')", "END"},
       "line 1: EXECUTE_COMMAND_LINE: Invalid command line"},
      {{"I = 4", "CALL SPLIT('abc', ' ', I)", "END"},
       "line 2: POS of SPLIT must be from 0 to the length of STRING, not 4 "
       "with a length of 3"},
      {{"CALL SPLIT('abc', ' ', I, .TRUE.)", "END"},
       "line 1: POS of SPLIT must be from 1 to the length of STRING + 1, not "
       "0 with a length of 3"},
      {{"DIMENSION IA(12)", "CALL S(IA)", "END", "SUBROUTINE S(IA)",
        "DIMENSION IA(*)", "CALL STAT('x', IA)", "END"},
       "line 6: an array argument of the intrinsic has 12 elements, but 13 "
       "are needed (in 'S', called at line 2)"},
      {{"PRINT *, FPUTC(6, 'a')", "END"},
       "line 1: recursive I/O: a function uses the unit of the I/O statement "
       "that calls it"},
  }, 70);
}

// Procedures as handlers of signals (ADR-062), beside
// test/programs/signal_handlers.f. Programs signal themselves only.
TEST_F(System, HandlersOfSignals) {
  // the number is that of the signal; gfortran passes it by value, which
  // no Fortran procedure can read
  Result r = run({"EXTERNAL H", "INTEGER GETPID", "COMMON K",
                  "CALL SIGNAL(30, H)", "CALL SIGNAL(31, H)",
                  "CALL KILL(GETPID(), 30)", "PRINT *, K",
                  "CALL KILL(GETPID(), 31)", "PRINT *, K", "END",
                  "SUBROUTINE H(N)", "COMMON K", "K = N", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          30\n          31\n");
  // SIGNAL returns a handler that it takes again
  r = run({"EXTERNAL H, H2", "INTEGER GETPID, OLD", "COMMON K",
           "I = SIGNAL(30, H)", "OLD = SIGNAL(30, H2)",
           "I = SIGNAL(30, OLD)", "I = KILL(GETPID(), 30)", "PRINT *, K",
           "END", "SUBROUTINE H", "COMMON K", "K = K + 1", "END",
           "SUBROUTINE H2", "COMMON K", "K = K + 10", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           1\n");
  // one that is active waits until it has returned
  r = run({"EXTERNAL H", "COMMON K", "CALL SIGNAL(30, H)", "CALL H",
           "PRINT *, K", "END", "SUBROUTINE H", "COMMON K",
           "INTEGER GETPID", "K = K + 1",
           "IF (K .LT. 4) CALL KILL(GETPID(), 30)", "PRINT *, 'H', K",
           "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " H           1\n H           2\n H           3\n"
                   " H           4\n           4\n");
  // the end of the program and errors within a handler
  r = run({"EXTERNAL H", "INTEGER GETPID", "CALL SIGNAL(30, H)",
           "CALL KILL(GETPID(), 30)", "PRINT *, 1", "END",
           "SUBROUTINE H", "STOP 3", "END"});
  EXPECT_EQ(r.status, 3);
  EXPECT_EQ(r.out, "");
  EXPECT_EQ(r.err, "STOP 3\n");
  expect_errors({
      {{"EXTERNAL H", "INTEGER GETPID", "CALL SIGNAL(30, H)",
        "CALL KILL(GETPID(), 30)", "PRINT *, 1", "END", "SUBROUTINE H",
        "INTEGER A(3)", "I = 4", "A(I) = 1", "END"},
       "line 10: subscript 4 of dimension 1 of the array 'A' is outside its "
       "bounds 1:3 (in 'H', called at line 5)"},
      {{"EXTERNAL H", "CHARACTER*3 H", "CALL SIGNAL(30, H)", "END",
        "CHARACTER*3 FUNCTION H(N)", "H = 'A'", "END"},
       "line 3: the handler of a signal must not be the CHARACTER function "
       "'H'"},
      {{"CALL S(1)", "END", "SUBROUTINE S(P)", "EXTERNAL P",
        "CALL SIGNAL(30, P)", "END"},
       "line 5: the handler of a signal is not a procedure (in 'S', called at "
       "line 1)"},
  }, 70);
}

// SLEEP ends when the alarm comes, and a handler that is given both runs in
// loops without a statement as well.
TEST_F(System, Alarms) {
  Result r = run({"EXTERNAL H", "COMMON K", "CALL ALARM(1, H)",
                  "I = TIME()", "CALL SLEEP(60)", "J = TIME() - I",
                  "PRINT *, K, J .LT. 50", "CALL ALARM(1, H, J)",
                  "DO WHILE (K .EQ. 1)", "END DO", "PRINT *, K, J",
                  "END", "SUBROUTINE H", "COMMON K", "K = K + 1", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           1 T\n           2           0\n");
}

// Signals that come at the worst moments of a wait. The programs read the pipe
// PIPE, to which nobody writes but the test.
struct Waits : System {
  Waits() {
    ::mkfifo("PIPE", 0600);
    mPipe = ::open("PIPE", O_RDWR);
    waits = 0;
    // a signal that got lost would make the program wait for ever
    mRescue = std::thread([this] {
      sigset_t all;
      sigfillset(&all);
      ::pthread_sigmask(SIG_SETMASK, &all, nullptr);
      std::unique_lock lock(mMutex);
      if (mEnd.wait_for(lock, std::chrono::seconds(10), [this] {
        return mEnded;
      })) return;
      ADD_FAILURE() << "the program still waits";
      for (int i = 0; i < 20; ++i)
        write_line("99");
    });
  }
  ~Waits() override {
    {
      std::lock_guard lock(mMutex);
      mEnded = true;
    }
    mEnd.notify_all();
    mRescue.join();
    before_block = nullptr;
    after_block = nullptr;
    ::close(mPipe);
  }
  void write_line(const std::string& text) const {
    std::string line = text + "\n";
    ASSERT_EQ(::write(mPipe, line.data(), line.size()),
              static_cast<ssize_t>(line.size()));
  }

private:
  int mPipe;
  bool mEnded = false;
  std::mutex mMutex;
  std::condition_variable mEnd;
  std::thread mRescue;
};

TEST_F(Waits, SignalBeforeTheBlock) {
  const std::string text = source({
      "EXTERNAL H", "COMMON K", "CALL SIGNAL(30, H)",
      "OPEN (1, FILE='PIPE')", "READ (1, *) I", "PRINT *, I, K", "END",
      "SUBROUTINE H", "COMMON K", "K = K + 1", "END"});
  for (std::function<void(int)>* hook : {&before_block, &after_block}) {
    waits = 0;
    // in the first wait, then in the second, after a handler
    *hook = [this](int wait) {
      if (wait <= 2) ::raise(30);
      if (wait == 3) write_line("7");
    };
    Result r = run(text);
    EXPECT_EQ(r.error, "");
    EXPECT_EQ(r.out, "           7           2\n");
    // each handler ran before the next wait
    EXPECT_EQ(waits, 3);
    *hook = nullptr;
  }
}

TEST_F(Waits, TwoSignalsAtOnce) {
  before_block = [this](int wait) {
    if (wait == 1) {
      ::raise(31);
      ::raise(30);
    }
    if (wait == 2) write_line("7");
  };
  Result r = run({"EXTERNAL H, H2", "CALL SIGNAL(30, H)",
                  "CALL SIGNAL(31, H2)", "OPEN (1, FILE='PIPE')",
                  "READ (1, *) I", "PRINT *, I", "END",
                  "SUBROUTINE H(N)", "PRINT *, N", "END",
                  "SUBROUTINE H2(N)", "PRINT *, N", "END"});
  EXPECT_EQ(r.error, "");
  // that of 31 interrupts the other one
  EXPECT_EQ(r.out, "          31\n          30\n           7\n");
}

// A handler that reads itself: its own signal waits for its end and does not
// keep the wait from waiting, another one is served.
TEST_F(Waits, WithinAHandler) {
  std::clock_t before = std::clock();
  before_block = [this](int wait) {
    if (wait == 1) ::raise(30);
    if (wait == 2) {
      ::raise(30);
      ::raise(31);
    }
    // 3: after the handler of 31; time enough for a loop to be seen
    if (wait == 3) {
      ::raise(30);
      std::thread([this] {
        sigset_t all;
        sigfillset(&all);
        ::pthread_sigmask(SIG_SETMASK, &all, nullptr);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        write_line("1");
      }).detach();
    }
    if (wait > 4) write_line("2");
  };
  Result r = run({"EXTERNAL H, H2", "CALL SIGNAL(30, H)",
                  "CALL SIGNAL(31, H2)", "OPEN (1, FILE='PIPE')",
                  "OPEN (2, FILE='PIPE')", "READ (1, *) I",
                  "PRINT *, 'MAIN'", "END",
                  "SUBROUTINE H", "PRINT *, 'H'", "READ (2, *) J",
                  "PRINT *, 'END'", "END",
                  "SUBROUTINE H2", "PRINT *, 'H2'", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out.substr(0, 12), " H\n H2\n END\n");
  EXPECT_LE(waits, 7);
  EXPECT_LT(std::clock() - before, CLOCKS_PER_SEC / 10);
}

TEST_F(Waits, Sleep) {
  using Clock = std::chrono::steady_clock;
  // one that comes just before it sleeps ends it
  before_block = [](int wait) {
    if (wait == 1) ::raise(30);
  };
  Clock::time_point start = Clock::now();
  Result r = run({"EXTERNAL H", "CALL SIGNAL(30, H)", "CALL SLEEP(5)",
                  "PRINT *, 'END'", "END", "SUBROUTINE H", "PRINT *, 'H'",
                  "END"});
  EXPECT_EQ(r.out, " H\n END\n");
  EXPECT_LT(Clock::now() - start, std::chrono::seconds(4));
  // but not that of a handler which is active, as it runs only later
  start = Clock::now();
  waits = 0;
  r = run({"EXTERNAL H", "COMMON K", "CALL SIGNAL(30, H)", "CALL H",
           "PRINT *, 'END'", "END", "SUBROUTINE H", "COMMON K", "K = K + 1",
           "PRINT *, 'H'", "IF (K .EQ. 1) CALL SLEEP(1)", "END"});
  EXPECT_EQ(r.out, " H\n H\n END\n");
  EXPECT_GE(Clock::now() - start, std::chrono::seconds(1));
  EXPECT_LE(waits, 3);
}

// An alarm that its handler sets anew ends a READ after some of them.
TEST_F(Waits, AlarmsInARow) {
  before_block = [](int) { ::raise(SIGALRM); };
  Result r = run({"EXTERNAL H", "CALL ALARM(100, H)",
                  "OPEN (1, FILE='PIPE')", "READ (1, *) I", "END",
                  "SUBROUTINE H", "SAVE", "K = K + 1", "CALL SET",
                  "IF (K .EQ. 50) STOP 4", "END",
                  "SUBROUTINE SET", "EXTERNAL H", "CALL ALARM(100, H)",
                  "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.status, 4);
  EXPECT_EQ(waits, 50);
  EXPECT_EQ(alarm(0), 0U);
}

// Nothing of a program's signals is left when it has ended.
TEST_F(System, SignalsEndWithTheProgram) {
  auto before = std::signal(SIGUSR1, SIG_IGN);
  for (const char* end : {"CONTINUE", "STOP", "I = 1/K"}) {
    run({"EXTERNAL H", "INTEGER GETPID", "CALL SIGNAL(30, H)",
         "CALL SIGNAL(31, 1)", "CALL ALARM(100, H)",
         "CALL KILL(GETPID(), 30)", end, "END", "SUBROUTINE H",
         "PRINT *, 'H'", "END"});
    EXPECT_EQ(alarm(0), 0u) << end;
    EXPECT_EQ(std::signal(SIGUSR1, SIG_IGN), SIG_IGN) << end;
    EXPECT_EQ(std::signal(SIGUSR2, SIG_DFL), SIG_DFL) << end;
    EXPECT_EQ(std::signal(SIGALRM, SIG_DFL), SIG_DFL) << end;
    EXPECT_EQ(signals_pending, 0) << end;
  }
  std::signal(SIGUSR1, before);
}

// Only a program with a procedure as a handler looks for signals.
TEST_F(System, PollsForSignals) {
  std::string code = disassembly({"EXTERNAL H", "I = SIGNAL(30, 0)",
                                  "CALL H", "END", "SUBROUTINE H",
                                  "END"});
  EXPECT_EQ(code.find("POLL"), std::string::npos) << code;
  code = disassembly({"EXTERNAL H", "I = 1", "CALL SIGNAL(30, H)",
                      "10    IF (I .EQ. 1) GO TO 10", "END",
                      "SUBROUTINE H", "END"});
  std::size_t polls = 0;
  for (std::size_t at = 0;
       (at = code.find("POLL", at)) != std::string::npos; ++at)
    ++polls;
  // three statements, and each END
  EXPECT_EQ(polls, 5u) << code;
  EXPECT_NE(code.find("HANDLER"), std::string::npos) << code;
}

// PUT= is only read: any array expression will do.
TEST_F(System, SeedsThatAreExpressions) {
  EXPECT_EQ(run_with({"INTEGER S(8), M(2,8)", "DATA S /1,2,3,4,5,6,7,8/",
                      "M = 9", "M(1,:) = S", "K = 8",
                      "CALL RANDOM_SEED(PUT=S+1)",
                      "CALL RANDOM_NUMBER(X)", "PRINT '(F11.9)', X",
                      "CALL RANDOM_SEED(PUT=[(I, I=1,K)])",
                      "CALL RANDOM_NUMBER(X)", "PRINT '(F11.9)', X",
                      "CALL RANDOM_SEED(PUT=M(1,8:1:-1)*1)",
                      "CALL RANDOM_NUMBER(X)", "PRINT '(F11.9)', X",
                      "CALL RANDOM_SEED(PUT=(CSHIFT(S,3)))",
                      "CALL RANDOM_NUMBER(X)", "PRINT '(F11.9)', X",
                      "PRINT '(8I2)', S", "END"}, "").out,
            "0.471074879\n0.471070886\n0.471072197\n0.471066833\n"
            " 1 2 3 4 5 6 7 8\n");
  Result r = run_with({"K = 7", "CALL RANDOM_SEED(PUT=[(I, I=1,K)])", "END"},
                      "");
  EXPECT_EQ(r.error, "line 2: an array argument of the intrinsic "
                     "has 7 elements, but 8 are needed");
}

// A Target is three slots: an address, a count or a length, and the form.
TEST_F(System, Disassembly) {
  std::string code = disassembly({"DIMENSION A(4)", "CALL RANDOM_NUMBER(A)",
                                  "CALL RANDOM_SEED(SIZE=I)", "END"});
  EXPECT_NE(code.find("ARRAY_DATA   0 ; A"), std::string::npos) << code;
  EXPECT_NE(code.find("RANDOM_NUMBER"), std::string::npos) << code;
  // a constant
  EXPECT_EQ(code.find("RANDOM_SEED"), std::string::npos) << code;
}

TEST_F(System, ArgumentsOfTheProgram) {
  Result r = run_with({"CHARACTER*3 C, D*9", "PRINT *, IARGC()",
                       "DO 1 I = -1, 3", "CALL GETARG(I, C)",
                       "1     PRINT *, C",
                       "CALL GET_COMMAND_ARGUMENT(2, C, J, K)",
                       "PRINT *, C, J, K",
                       "CALL GET_COMMAND(D, J, K)", "PRINT *, D, J, K",
                       "CALL GET_COMMAND_ARGUMENT(1_4, D, STATUS=K)",
                       "PRINT *, D, K", "END"},
                      "", {"prog", "a b", "long one"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "           2\n    \n pro\n a b\n lon\n    \n"
            " lon           8          -1\n"
            " prog a b           17          -1\n"
            " a b                 0\n");
  // a VM without a program name
  r = run_with({"PRINT *, IARGC()", "END"}, "");
  EXPECT_EQ(r.out, "           0\n");
}

// Hostile numbers change nothing and are no undefined behaviour.
TEST_F(System, ExtremeArguments) {
  Result r = run({"INTEGER*8 BIG", "INTEGER FSEEK1", "CHARACTER*2 C",
                  "INTEGER V(9)",
                  "BIG = 9223372036854775807_8",
                  "PRINT *, FNUM(BIG), FTELL(BIG), ISATTY(-BIG)",
                  "PRINT *, FSEEK1(BIG), FSEEK1(-BIG - 1)",
                  "PRINT *, SIGNAL(BIG, 0), SIGNAL(-1, 1), SIGNAL(0, 0)",
                  "PRINT *, MALLOC(BIG), MALLOC(-1)",
                  "PRINT *, '[', TTYNAM(-BIG), CTIME(BIG), ']'",
                  "CALL GMTIME(2147483647, V)", "PRINT *, V(6)",
                  "CALL SLEEP(-BIG)",
                  "CALL ALARM(-BIG, 0, I)", "PRINT *, I",
                  "CALL GETARG(-32767_2, C)", "PRINT *, C",
                  "PRINT *, OUT_OF_RANGE(BIG, 1), OUT_OF_RANGE(-BIG, 1_8)",
                  "PRINT *, SELECTED_LOGICAL_KIND(BIG)",
                  "PRINT *, SELECTED_LOGICAL_KIND(-BIG)", "END",
                  "INTEGER FUNCTION FSEEK1(OFFSET)",
                  "INTEGER*8 OFFSET",
                  "OPEN (10, FILE='x')",
                  "CALL FSEEK(10, OFFSET, 0, I)",
                  "CALL FSEEK(10, OFFSET, 2, J)",
                  "FSEEK1 = I + J", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "          -1                   -1 F\n"
            "          -2          -2\n"
            "          -1          -1          -1\n"
            "                    0                    0\n"
            " []\n"
            "         138\n"
            "          -1\n"
            "   \n"
            " T F\n"
            "          -1\n"
            "           1\n");
}

// FGET shares the buffer of standard input with READ; gfortran loses what
// READ has in its buffer.
TEST_F(System, CharactersOfStandardInput) {
  Result r = run_with({"CHARACTER*1 C", "CHARACTER*8 D",
                       "CALL FGET(C)", "READ (*, '(A)') D", "PRINT *, C, D",
                       "1     CALL FGET(C, I)", "IF (I .NE. 0) GO TO 2",
                       "PRINT *, ICHAR(C)", "GO TO 1",
                       "2     PRINT *, I, '[', C, ']'",
                       "CALL FGETC(5, C, I)", "PRINT *, I", "END"},
                      "abc\nd\n");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " abc      \n         100\n          10\n"
                   "          -1 [ ]\n          -1\n");
}

// An output that is no file has no position (one that is: cli_seek_output).
// gfortran waits for ever where FTELL is in the PRINT.
TEST_F(System, PositionOfStandardOutput) {
  Result r = run({"PRINT *, FTELL(6)", "CALL FSEEK(6, 0, 0, I)",
                  "PRINT *, I", "END"});
  EXPECT_EQ(r.out, "                   -1\n          -1\n");
}

TEST_F(System, BackspaceAfterTheEnd) {
  Result r = run({"OPEN (10, FILE='x')", "WRITE (10, '(A)') 'one', 'two'",
                  "CALL FSEEK(10, 5000, 1)", "BACKSPACE 10",
                  "PRINT *, FTELL(10)", "BACKSPACE 10", "PRINT *, FTELL(10)",
                  "WRITE (10, '(A)') 'last'", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "                    8\n                    4\n");
  EXPECT_EQ(content("x"), "one\nlast\n");
  // the record there has a start before the end
  r = run({"OPEN (10, FILE='x')", "WRITE (10, '(A)') 'one'",
           "CALL FPUTC(10, 'q')", "CALL FSEEK(10, 9, 1)", "BACKSPACE 10",
           "PRINT *, FTELL(10)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "                    4\n");
}

TEST_F(System, ValuesOfTheMask) {
  Result r = run({"CALL UMASK(-1, I)", "CALL UMASK(100000, J)",
                  "CALL UMASK(I, K)", "PRINT *, J, K", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "        4095        1696\n");
}

TEST_F(System, DirectoryWithoutPlace) {
  Result r = run({"CHARACTER*4 C", "I = 1", "CALL GETCWD(C(2:I), J)",
                  "PRINT *, J", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          22\n");
}

// gfortran goes on with what READ has in its buffer.
TEST_F(System, SeekAfterRead) {
  create("x", "one\ntwo\n");
  Result r = run({"CHARACTER*3 C", "OPEN (10, FILE='x')",
                  "READ (10, '(A)') C", "CALL FSEEK(10, 0, 0)",
                  "READ (10, '(A)') C", "PRINT *, C",
                  "CALL FSEEK(10, 1, 0)", "CALL FPUTC(10, 'N')",
                  "CLOSE (10)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " one\n");
  EXPECT_EQ(content("x"), "oNe\ntwo\n");
}

// As in gfortran a WRITE ends the file unless the last statement was a WRITE;
// FSEEK, FPUTC and FGETC are none.
TEST_F(System, WriteAfterCharacters) {
  for (std::string move : {"CALL FPUTC(10, 'z')", "CALL FGETC(10, C)"}) {
    Result r = run({"CHARACTER*1 C", "OPEN (10, FILE='x', "
                    "FORM='UNFORMATTED')", "WRITE (10) 'AB'",
                    "WRITE (10) 'DCD'", "CALL FSEEK(10, 1, 0)", move,
                    "WRITE (10) 'FDA'", "CLOSE (10)", "END"});
    EXPECT_EQ(r.error, "");
    EXPECT_EQ(content("x").size(), 21U) << move;
    EXPECT_EQ(content("x").substr(17), std::string("\3\0\0\0", 4));
    std::filesystem::remove("x");
    r = run({"CHARACTER*1 C", "OPEN (10, FILE='x')",
             "WRITE (10, '(A)') 'abcdef'", "CALL FSEEK(10, 1, 0)", move,
             "CALL FSEEK(10, 2, 0)", "WRITE (10, '(A)') 'X'", "CLOSE (10)",
             "END"});
    EXPECT_EQ(r.error, "");
    EXPECT_EQ(content("x").substr(2), "X\nef\n") << move;
    std::filesystem::remove("x");
  }
}

TEST_F(System, ErrorTexts) {
  Result r = run({"CHARACTER*9 C", "PRINT *, IERRNO()",
                  "OPEN (10, FILE='none', STATUS='OLD', IOSTAT=I)",
                  "PRINT *, I, IERRNO()", "CALL GERROR(C)",
                  "PRINT *, C, '|'", "CALL PERROR('my text  ')",
                  "CALL PERROR(' ')", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           0\n           2           2\n No such  |\n");
  EXPECT_EQ(r.err, "my text: No such file or directory\n"
                   "No such file or directory\n");
}

TEST_F(System, Backtrace) {
  Result r = run({"CALL S", "END", "SUBROUTINE S", "I = F(1)", "END",
                  "FUNCTION F(I)", "CALL BACKTRACE", "F = I", "END"});
  EXPECT_EQ(r.err, "line 7 of 'F'\nline 4 of 'S'\n"
                   "line 1 of the main program\n");
}

// Without WAIT the command runs on; the program sees its output later.
TEST_F(System, CommandsInTheBackground) {
  Result r = run({"LOGICAL L",
                  "CALL EXECUTE_COMMAND_LINE('sleep 0.2; echo a > x', "
                  ".FALSE.)",
                  "INQUIRE (FILE='x', EXIST=L)", "PRINT *, L",
                  "DO 1 I = 1, 50", "CALL SYSTEM('sleep 0.1')",
                  "INQUIRE (FILE='x', EXIST=L)", "1     IF (L) GO TO 2",
                  "2     PRINT *, L", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " F\n T\n");
}

// TRANSFER to a longer type: zero bytes; gfortran leaves them undefined.
TEST_F(System, TransferToLongerValues) {
  Result r = run({"CHARACTER*8 C", "CHARACTER*2 T", "INTEGER*8 K",
                  "T = 'AB'", "I = 1145258561",
                  "PRINT *, TRANSFER(T, 1), TRANSFER(I, K)",
                  "PRINT *, TRANSFER('AB', 1), TRANSFER(1145258561, 1_8)",
                  "C = TRANSFER(I, C)",
                  "PRINT *, C(1:4), (ICHAR(C(J:J)), J = 5, 8)",
                  "PRINT *, TRANSFER(TRANSFER(1.5, 1), 1.0)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "       16961           1145258561\n"
            "       16961           1145258561\n"
            " ABCD           0           0           0           0\n"
            "   1.50000000    \n");
}

} // namespace f77i
