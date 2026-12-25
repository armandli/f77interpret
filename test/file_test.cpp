#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <unistd.h>

#include <csignal>
#include <cstdlib>

#include <filesystem>
#include <initializer_list>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <interp_fixture.h>
#include <temp_directory.h>

// Units and files (ADR-052), beside the program file_units. Expected values
// are those of gfortran -std=legacy (GCC 16) unless a test says otherwise.

namespace f77i {

using interp_test::Result;
using interp_test::run;
using parser_test::source;


namespace {

struct Files : interp_test::FileTest {};

} // namespace

TEST_F(Files, UnitsNeedNoOpen) {
  Result r = run({"DO 10 I = 11, 12", "WRITE (I, '(I3)') I",
                  "   10 WRITE (I, *) I", "REWIND 11", "READ (11, '(I3)') J",
                  "READ (11, '(I12)') K", "PRINT *, J, K",
                  "CLOSE (11, STATUS='DELETE')",
                  "OPEN (13, FILE='fort.11', STATUS='OLD', IOSTAT=I)",
                  "OPEN (13, FILE='fort.12', STATUS='OLD', IOSTAT=J)",
                  "PRINT *, I, J", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          11          11\n           2           0\n");
}

TEST_F(Files, WriteEndsTheFile) {
  Result r = run({"CHARACTER C", "OPEN (10, FILE='a')",
                  "WRITE (10, '(A)') 'a', 'b', 'c', 'd'", "REWIND 10",
                  "READ (10, '(A)') C", "WRITE (10, '(A)') 'x'",
                  "READ (10, '(A)', IOSTAT=I) C", "PRINT *, I", "REWIND 10",
                  "DO 10 J = 1, 9", "READ (10, '(A)', END=20) C",
                  "   10 PRINT *, C", "   20 PRINT *, J", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          -1\n a\n x\n           3\n");
}

// READ after the end is an error of its own, until the unit moves.
TEST_F(Files, StateAfterTheEnd) {
  Result r = run({"CHARACTER C", "OPEN (10, FILE='a')",
                  "WRITE (10, '(A)') 'a', 'b'", "READ (10, '(A)', IOSTAT=I) C",
                  "READ (10, '(A)', IOSTAT=J) C", "PRINT *, I, J",
                  "BACKSPACE 10", "READ (10, '(A)', IOSTAT=I) C", "PRINT *, I",
                  "BACKSPACE 10", "BACKSPACE 10",
                  "READ (10, '(A)', IOSTAT=I) C", "PRINT *, I, C",
                  "READ (10, '(A)', IOSTAT=I) C",
                  "WRITE (10, '(A)', IOSTAT=J) 'c'", "REWIND 10",
                  "READ (10, '(//, A)') C", "PRINT *, I, J, C", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "          -1        5008\n          -1\n           0 b\n"
            "          -1           0 c\n");
}

TEST_F(Files, Endfile) {
  Result r = run({"CHARACTER C", "OPEN (10, FILE='a')",
                  "WRITE (10, '(A)') 'a', 'b'", "REWIND 10", "ENDFILE 10",
                  "ENDFILE (10, IOSTAT=I)", "READ (10, '(A)', IOSTAT=J) C",
                  "PRINT *, I, J", "REWIND 10", "READ (10, '(A)', IOSTAT=I) C",
                  "PRINT *, I", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "        5001        5008\n          -1\n");
}

// ENDFILE on a unit that only reads fails, and the unit stays where it is.
TEST_F(Files, EndfileOfAReadOnlyUnit) {
  create("a", "one\ntwo\n");
  Result r = run({"CHARACTER*3 C", "OPEN (10, FILE='a', ACTION='READ')",
                  "ENDFILE (10, IOSTAT=I)", "READ (10, '(A)', IOSTAT=J) C",
                  "PRINT *, I, J, C", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          22           0 one\n");
}

// Only a BACKSPACE that has to look for a record needs to read.
TEST_F(Files, BackspaceOfAWriteOnlyUnit) {
  Result r = run({"OPEN (10, FILE='a', ACTION='WRITE')",
                  "BACKSPACE (10, IOSTAT=I)", "WRITE (10, '(A)') 'a', 'b'",
                  "BACKSPACE (10, IOSTAT=J)", "PRINT *, I, J",
                  "ENDFILE 10", "BACKSPACE (10, IOSTAT=I)", "REWIND 10",
                  "BACKSPACE (10, IOSTAT=J)", "PRINT *, I, J",
                  "ENDFILE 10", "BACKSPACE (10, IOSTAT=I)",
                  "BACKSPACE (10, IOSTAT=J)", "PRINT *, I, J", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "           0           9\n           0           0\n"
            "           0           0\n");
}

TEST_F(Files, CarriageReturnsAndTheLastNewline) {
  Result r = run({"CHARACTER*4 C, D", "CHARACTER CR", "OPEN (10, FILE='a')",
                  "CR = CHAR(13)",
                  "WRITE (10, '(A)') 'ab'//CR, CR, 'c'//CR//'d'",
                  "WRITE (10, '(A, $)') 'last'", "REWIND 10",
                  "READ (10, '(A)') C", "PRINT *, C, '|'", "READ (10, '(A)') C",
                  "PRINT *, C, '|'", "READ (10, '(A)') C", "READ (10, '(A)') D",
                  "PRINT *, C, D, '|'", "READ (10, '(A)', IOSTAT=I) C",
                  "PRINT *, I, C", "READ (10, '(A)', IOSTAT=I) C", "PRINT *, I",
                  "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            " ab  |\n     |\n c   d   |\n           0 last\n          -1\n");
}

// Longer than the buffers, and BACKSPACE over them
TEST_F(Files, LongRecords) {
  Result r = run({"CHARACTER*7 C, D", "CHARACTER*100000 L",
                  "OPEN (10, FILE='a')", "L = 'begin'", "L(99994:) = 'theend'",
                  "WRITE (10, '(A)') 'one', L, L//L//L, 'two'", "REWIND 10",
                  "READ (10, '(/, T99994, A)') C",
                  "READ (10, '(T199994, A, T300001, A1)') D", "PRINT *, C, D",
                  "BACKSPACE 10", "BACKSPACE 10", "READ (10, '(A)') C",
                  "PRINT *, C", "READ (10, '()')", "BACKSPACE 10",
                  "READ (10, '(A)') C", "READ (10, '(A)') D", "PRINT *, C, D",
                  "CLOSE (10, STATUS='DELETE')", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " theend theend \n begin  \n begin  two    \n");
}

// The position holds over many buffers.
TEST_F(Files, ManyRecords) {
  Result r = run({"OPEN (10, FILE='a')", "DO 10 I = 1, 50000",
                  "   10 WRITE (10, '(I6)') I", "REWIND 10", "N = 0",
                  "DO 20 I = 1, 50000", "READ (10, '(I6)') J",
                  "   20 IF (I .NE. J) N = N + 1", "DO 30 I = 1, 20000",
                  "   30 BACKSPACE 10", "READ (10, '(I6)') J", "PRINT *, N, J",
                  "WRITE (10, '(I6)') -1", "BACKSPACE 10", "BACKSPACE 10",
                  "READ (10, '(I6)') J, K", "READ (10, '(I6)', IOSTAT=I) L",
                  "PRINT *, J, K, I", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "           0       30001\n       30001          -1          -1\n");
}

TEST_F(Files, OpenOfAConnectedUnit) {
  Result r = run({"CHARACTER*2 C", "CHARACTER*7 S", "S = 'REPLACE'",
                  "OPEN (10, FILE='a')", "WRITE (10, '(A)') '1 ', '2 '",
                  "REWIND 10", "READ (10, '(A)') C",
                  "OPEN (10, FILE='a', BLANK='ZERO', IOSTAT=I)",
                  "READ (10, '(I2)') J", "PRINT *, I, J",
                  "OPEN (10, STATUS=S, IOSTAT=I)",
                  "OPEN (10, ACTION='READ', IOSTAT=J)", "PRINT *, I, J",
                  "OPEN (10, FILE='b')", "WRITE (10, '(A)') 'b'",
                  "OPEN (11, FILE='a')", "READ (11, '(A)') C", "PRINT *, C",
                  "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           0          20\n        5002        5002\n 1 \n");
}

// A wrong value leaves the unit connected, so the next WRITE goes on in its
// file. A scratch file with a name, and a file that is not there, do not.
TEST_F(Files, WrongValueInAnOpenOfAConnectedUnit) {
  for (const char* spec : {"STATUS=C", "ACCESS=C", "FORM=C", "BLANK=C",
                           "ACTION=C", "POSITION=C",
                           "ACCESS='APPEND',POSITION=D"}) {
    Result r = run({"CHARACTER*6 C, D", "DATA C, D /'ODL', 'REWIND'/",
                    "OPEN (10, FILE='result')", "WRITE (10, '(A)') 'one'",
                    s::string("OPEN(10,FILE='b',IOSTAT=I,") + spec + ")",
                    "WRITE (10, '(A)') 'two'", "REWIND 10",
                    "READ (10, '(A, /, A)') C, D", "PRINT *, I, C, D", "END"});
    EXPECT_EQ(r.error, "") << spec;
    EXPECT_EQ(r.out, "        5002 one   two   \n") << spec;
  }
  struct Case {
    const char* specs;
    const char* out;
  };
  for (const Case& c :
       {Case{"FILE='b', STATUS=C", "        5002  one two    \n"},
        Case{"FILE='no/x'", "           2  one two    \n"}}) {
    Result r = run({"CHARACTER*7 C", "CHARACTER*4 A", "DATA C /'SCRATCH'/",
                    "OPEN (10, FILE='result', STATUS='REPLACE')",
                    "WRITE (10, '(A)') 'one'",
                    s::string("OPEN (10, IOSTAT=I, ") + c.specs + ")",
                    "WRITE (10, '(A)') 'two'", "CLOSE (10)",
                    "OPEN (11, FILE='result')", "READ (11, '(A)') A",
                    "OPEN (11, FILE='fort.10')", "READ (11, '(A)') C",
                    "PRINT *, I, ' ', A, C",
                    "CLOSE (11, STATUS='DELETE')", "END"});
    EXPECT_EQ(r.error, "") << c.specs;
    EXPECT_EQ(r.out, c.out) << c.specs;
  }
}

// A write that fails in a statement with a handled error of its own is
// reported by the next use of the unit: 27 is EFBIG. The runtime of gfortran
// ends the program instead. The part of a line that was written is gone, so
// the short last record of the last program fits.
TEST_F(Files, WriteErrorAfterAnErrorOfTheFormat) {
  rlimit old;
  ASSERT_EQ(getrlimit(RLIMIT_FSIZE, &old), 0);
  auto handler = std::signal(SIGXFSZ, SIG_IGN);
  rlimit limit = old;
  limit.rlim_cur = 1024;
  ASSERT_EQ(setrlimit(RLIMIT_FSIZE, &limit), 0);
  s::vector<Result> results;
  for (const char* next : {"CLOSE (10, IOSTAT=J)", "REWIND (10, IOSTAT=J)",
                           "ENDFILE (10, IOSTAT=J)",
                           "BACKSPACE (10, IOSTAT=J)",
                           "OPEN (10, FILE='b', IOSTAT=J)",
                           "WRITE (10, '(A)', IOSTAT=J) 'x'"})
    results.push_back(
        run({"CHARACTER*4095 B", "B = 'x'",
             "OPEN (10, FILE='a', STATUS='REPLACE')", "DO 10 K = 1, 15",
             "WRITE (10, '(A)', IOSTAT=I) B",
             "   10 IF (I .NE. 0) PRINT *, K, I",
             "WRITE (10, '(A / I5)', IOSTAT=I) B, 1.5", next,
             "PRINT *, I, J", "END"}));
  setrlimit(RLIMIT_FSIZE, &old);
  std::signal(SIGXFSZ, handler);
  for (const Result& r : results)
    EXPECT_EQ(r.out, "        5006          27\n");
  for (const Result& r : results)
    EXPECT_EQ(r.error, "");
}

// Whole lines that the system took before an error stay.
TEST_F(Files, WriteErrorKeepsWholeLines) {
  rlimit old;
  ASSERT_EQ(getrlimit(RLIMIT_FSIZE, &old), 0);
  auto handler = std::signal(SIGXFSZ, SIG_IGN);
  rlimit limit = old;
  limit.rlim_cur = 1024;
  ASSERT_EQ(setrlimit(RLIMIT_FSIZE, &limit), 0);
  Result r = run({"CHARACTER*299 B", "B = 'x'", "OPEN (10, FILE='a')",
                  "DO 10 K = 1, 5", "   10 WRITE (10, '(A)') B",
                  "CLOSE (10, IOSTAT=I)", "PRINT *, I", "END"});
  setrlimit(RLIMIT_FSIZE, &old);
  std::signal(SIGXFSZ, handler);
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          27\n");
  EXPECT_EQ(content("a").size(), 900);
}

// A record is lost as a whole, wherever the limit of the file cuts it: here
// its last character fills the buffer, or parts of it are written before its
// end. The next record is a line of its own.
TEST_F(Files, WriteErrorDropsTheWholeRecord) {
  rlimit old;
  ASSERT_EQ(getrlimit(RLIMIT_FSIZE, &old), 0);
  auto handler = std::signal(SIGXFSZ, SIG_IGN);
  rlimit limit = old;
  limit.rlim_cur = 61440;
  ASSERT_EQ(setrlimit(RLIMIT_FSIZE, &limit), 0);
  s::vector<Result> results;
  for (const char* second : {"WRITE (10, '(A)', IOSTAT=I) B(1:65532)",
                             "WRITE (10, *, IOSTAT=I) (B, K = 1, 3)"}) {
    results.push_back(run({"CHARACTER*66000 B", "B = 'x'",
                           "OPEN (10, FILE='a', STATUS='REPLACE')",
                           "WRITE (10, '(A)') 'one'", second,
                           "BACKSPACE 10", "WRITE (10, '(A)') 'two'",
                           "CLOSE (10)", "PRINT *, I", "END"}));
    results.back().out += content("a");
  }
  setrlimit(RLIMIT_FSIZE, &old);
  std::signal(SIGXFSZ, handler);
  for (const Result& r : results) {
    EXPECT_EQ(r.error, "");
    EXPECT_EQ(r.out, "          27\none\ntwo\n");
  }
}

// What others append to the same file stays when a write fails. macOS shares
// the descriptor, so its writes go to the end of the file, while the limit
// counts from its own offset: 40000 of the last 50000 bytes are written.
TEST_F(Files, WriteErrorInASharedFile) {
  rlimit old;
  ASSERT_EQ(getrlimit(RLIMIT_FSIZE, &old), 0);
  auto handler = std::signal(SIGXFSZ, SIG_IGN);
  int log = ::open("log", O_WRONLY | O_CREAT | O_APPEND, 0644);
  ASSERT_GE(log, 0);
  rlimit limit = old;
  limit.rlim_cur = 100000;
  ASSERT_EQ(setrlimit(RLIMIT_FSIZE, &limit), 0);
  Result r = run({"CHARACTER*99 B", "B = 'own'",
                  "OPEN (10, FILE='/dev/fd/" + std::to_string(log) + "')",
                  "DO 10 K = 1, 600", "   10 WRITE (10, '(A)') B",
                  "CALL FLUSH(10)", "OPEN (11, FILE='log', ACCESS='APPEND')",
                  "DO 20 K = 1, 300", "   20 WRITE (11, '(A)') 'other'",
                  "CLOSE (11)", "DO 30 K = 1, 500",
                  "   30 WRITE (10, '(A)') B",
                  "CLOSE (10, IOSTAT=I)", "PRINT *, I", "END"});
  ::close(log);
  setrlimit(RLIMIT_FSIZE, &old);
  std::signal(SIGXFSZ, handler);
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          27\n");
  std::string expected;
  for (int i = 0; i < 600; ++i)
    expected += "own" + std::string(96, ' ') + "\n";
  for (int i = 0; i < 300; ++i) expected += "other\n";
  EXPECT_TRUE(content("log").starts_with(expected));
}

// BACKSPACE after a WRITE that failed goes to the start of its record; the
// record before stays.
TEST_F(Files, BackspaceAfterAFailedWrite) {
  for (const char* failing :
       {"WRITE (10, '(I3, F5.1)', IOSTAT=I) 5, 6",
        "WRITE (10, '(30000I3, F5.1)', IOSTAT=I) A, 6"}) {
    Result r = run({"INTEGER A(30000)", "OPEN (10, FILE='a')",
                    "WRITE (10, '(A)') 'one', 'two'", failing,
                    "BACKSPACE 10", "WRITE (10, '(A)') 'new'",
                    "WRITE (10, '(A, $)') 'open'", failing, "BACKSPACE 10",
                    "WRITE (10, '(A)') 'end'", "CLOSE (10)", "PRINT *, I",
                    "END"});
    EXPECT_EQ(r.error, "") << failing;
    EXPECT_EQ(r.out, "        5006\n") << failing;
    EXPECT_EQ(content("a"), "one\ntwo\nnew\nend\n") << failing;
    std::remove("a");
  }
}

TEST_F(Files, CloseCannotKeepAScratchFile) {
  Result r = run({"CHARACTER*4 C", "DATA C /'KEEP'/",
                  "OPEN (10, STATUS='SCRATCH')", "WRITE (10, '(A)') 'one'",
                  "CLOSE (10, STATUS=C, IOSTAT=I)", "WRITE (10, '(A)') 'two'",
                  "CLOSE (10)", "OPEN (11, FILE='fort.10', STATUS='OLD')",
                  "READ (11, '(A)') C", "PRINT *, I, C", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "        5002 two \n");
}

TEST_F(Files, StatusOfTheStandardUnits) {
  Result r = run({"OPEN (6, STATUS='OLD', IOSTAT=I)",
                  "OPEN (6, STATUS='UNKNOWN', IOSTAT=J)", "OPEN (6, IOSTAT=K)",
                  "PRINT *, I, J, K", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           0        5002           0\n");
}

TEST_F(Files, StandardOutputToAFile) {
  Result r = run({"PRINT *, 'screen'", "OPEN (6, FILE='a')", "PRINT *, 'file'",
                  "CLOSE (6)", "OPEN (11, FILE='a')", "READ (11, '(1X, A4)') I",
                  "WRITE (0, '(A4)') I", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " screen\n");
  EXPECT_EQ(r.err, "file\n");
}

TEST_F(Files, OpenErrors) {
  Result r = run({"CHARACTER*9 S",
                  "OPEN (10, FILE='none', STATUS='OLD', IOSTAT=I)",
                  "OPEN (10, FILE='no/such/file', IOSTAT=J)",
                  "OPEN (10, FILE='.', IOSTAT=K)", "PRINT *, I, J, K",
                  "S = 'wrong'", "OPEN (10, FILE='a', STATUS=S, IOSTAT=I)",
                  "OPEN (10, FILE='a', ACCESS=S, IOSTAT=J)",
                  "OPEN (10, FILE='a', FORM=S, IOSTAT=K)", "PRINT *, I, J, K",
                  "OPEN (10, FILE='a', BLANK=S, IOSTAT=I)",
                  "OPEN (10, FILE='a', ACTION=S, IOSTAT=J)",
                  "OPEN (10, FILE='a', POSITION=S, IOSTAT=K)",
                  "PRINT *, I, J, K", "OPEN (-1, FILE='a', IOSTAT=I)",
                  "CLOSE (10, STATUS=S, IOSTAT=J)", "PRINT *, I, J",
                  "OPEN (10, FILE='none', STATUS='OLD', ERR=10)",
                  "PRINT *, 'not here'", "   10 END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "           2           2          21\n"
            "        5002        5002        5002\n"
            "        5002        5002        5002\n        5002        5002\n");
}

// In an input list, in subscripts and in specifiers.
TEST_F(Files, FunctionsUseOtherUnits) {
  Result r = run({"INTEGER A(9)", "OPEN (10, FILE='a')",
                  "WRITE (10, '(3I3)') 1, 2, 3", "REWIND 10",
                  "READ (N(10), '(3I3)', IOSTAT=A(N(9))) "
                  "A(N(1)), A(N(2)), A(N(3))",
                  "PRINT *, A(1), A(2), A(3), A(9)", "END", "FUNCTION N(I)",
                  "WRITE (11, '(I3)') I", "READ (12, '(I3)', IOSTAT=J) K",
                  "REWIND 12", "N = I", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           1           2           3           0\n");
}

TEST_F(Files, ReadFromStandardInput) {
  Result r = run(source({"CHARACTER*3 C", "READ (*, '(I2)') I",
                         "READ (5, '(I2)') J", "READ '(A)', C",
                         "PRINT *, I, J, C", "READ (5, '(A)', END=10) C",
                         "PRINT *, 'not here'",
                         "   10 READ (*, '(A)', IOSTAT=I) C", "PRINT *, I",
                         "END"}),
                 "12\n34\nxyz\n");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          12          34 xyz\n        5008\n");
}

TEST_F(Files, EndOfTheProgramWritesAndClosesAll) {
  for (const char* last : {"CONTINUE", "STOP", "I = 1 / N"}) {
    Result r = run({"OPEN (10, FILE='a')", "WRITE (10, '(A)') 'one'",
                    "WRITE (11, *) 'two'", "WRITE (10, '(A, $)') 'open'",
                    last, "END"});
    EXPECT_EQ(r.status, last[0] == 'I' ? 70 : 0);
    EXPECT_EQ(content("a"), "one\nopen");
    EXPECT_EQ(content("fort.11"), " two\n");
  }
}

TEST_F(Files, ScratchFilesLeaveNothing) {
  std::filesystem::create_directory("tmp");
  const char* before = std::getenv("TMPDIR");
  std::string saved = before == nullptr ? "" : before;
  ::setenv("TMPDIR", "tmp", 1);
  Result r = run({"CHARACTER C", "OPEN (10, STATUS='SCRATCH')",
                  "WRITE (10, '(A)') 'x'", "REWIND 10", "READ (10, '(A)') C",
                  "CLOSE (10, STATUS='KEEP', IOSTAT=I)", "PRINT *, C, I",
                  "END"});
  if (before == nullptr) ::unsetenv("TMPDIR");
  else ::setenv("TMPDIR", saved.c_str(), 1);
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " x        5002\n");
  EXPECT_TRUE(std::filesystem::is_empty("tmp"));
}

// A function that uses the unit of the statement that calls it is an error,
// also with CLOSE and OPEN, which hang gfortran.
TEST_F(Files, RecursiveUseOfAUnit) {
  for (const char* statement :
       {"WRITE (10, *, IOSTAT=N) 1", "READ (10, '(I1)', IOSTAT=N) J",
        "CLOSE (10, IOSTAT=N)", "OPEN (10, FILE='b', IOSTAT=N)",
        "OPEN (10, IOSTAT=N)", "REWIND (10, IOSTAT=N)",
        "BACKSPACE (10, IOSTAT=N)", "ENDFILE (10, IOSTAT=N)"}) {
    create("a", "123\n456\n");
    Result r = run({"INTEGER A(9999)", "OPEN (10, FILE='a')",
                    "READ (10, '(2I1)', IOSTAT=I) A(N(1)), J",
                    "PRINT *, I, A(5021), J",
                    "WRITE (10, '(2I5)') 5, N(1)", "END",
                    "FUNCTION N(I)", statement, "CALL FLUSH(10)", "END"});
    EXPECT_EQ(r.error, "") << statement;
    EXPECT_EQ(r.out, "           0           1           2\n") << statement;
    EXPECT_EQ(content("a"), "123\n    5 5021\n") << statement;
  }
  // the statement goes on as if nothing had happened to another unit
  Result r = run({"PRINT *, 'a', N(1), 'b'", "END", "FUNCTION N(I)",
                  "CLOSE (10)", "OPEN (10, FILE='c')", "WRITE (10, *) I",
                  "CLOSE (10, STATUS='DELETE')", "N = I", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " a           1 b\n");
}

// gfortran crashes for some of these.
TEST_F(Files, NumbersOfNoUnit) {
  Result r = run({"INTEGER*8 L", "L = 5000000000_8", "K = -7",
                  "READ (K, '(I1)', IOSTAT=I) M", "REWIND (K, IOSTAT=J)",
                  "BACKSPACE (K, IOSTAT=N)", "PRINT *, I, J, N",
                  "ENDFILE (K, IOSTAT=I)", "CLOSE (K, IOSTAT=J)",
                  "WRITE (L, *, IOSTAT=N) 1", "PRINT *, I, J, N",
                  "L = -9223372036854775807_8 - 1",
                  "WRITE (L, *, IOSTAT=I) 1", "PRINT *, I",
                  "CALL FLUSH(77)", "CALL FLUSH(K)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "        5002        5005        5005\n"
            "        5005        5005        5005\n        5005\n");
}

TEST_F(Files, StandardStreamsDoNotMove) {
  Result r = run({"REWIND (6, IOSTAT=I)", "BACKSPACE (6, IOSTAT=J)",
                  "ENDFILE (6, IOSTAT=K)", "PRINT *, I, J, K",
                  "WRITE (5, *, IOSTAT=I) 1", "READ (6, '(I1)', IOSTAT=J) N",
                  "PRINT *, I, J", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "          29          29          22\n"
            "        5007        5007\n");
}

// PAUSE takes a line of what unit 5 has not read, also once that is closed.
TEST_F(Files, PauseSharesStandardInput) {
  Result r = run(source({"READ (5, '(I1)') I", "PAUSE", "READ (5, '(I1)') J",
                         "PRINT *, I, J", "CLOSE (5)", "PAUSE",
                         "PRINT *, 'end'", "END"}),
                 "1\ngo\n2\ngo\n3\n");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           1           2\n end\n");
}

TEST_F(Files, FlushWritesTheFile) {
  Result r = run({"CHARACTER C", "OPEN (10, FILE='a')", "WRITE (10, '(A)') 'x'",
                  "CALL FLUSH(10)", "OPEN (11, FILE='a')",
                  "READ (11, '(A)') C", "PRINT *, C", "WRITE (10, '(A)') 'y'",
                  "CALL FLUSH", "READ (11, '(A)') C", "PRINT *, C", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " x\n y\n");
}

TEST_F(Files, ErrorsNameTheFile) {
  EXPECT_EQ(run({"OPEN (10, FILE='none', STATUS='OLD')", "END"}).error,
            "line 1: cannot open the file 'none': No such file or directory");
  EXPECT_EQ(run({"OPEN (10, FILE='a', ACTION='READ', STATUS='REPLACE')",
                 "WRITE (10, *) 1", "END"}).error,
            "line 2: the unit is open for reading only");
}

} // namespace f77i
