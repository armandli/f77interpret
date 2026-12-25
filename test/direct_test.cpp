#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>

#include <csignal>

#include <string>

#include <gtest/gtest.h>

#include <interp_fixture.h>
#include <temp_directory.h>

// Direct access (ADR-053), beside the program direct_access. Expected values
// are those of gfortran -std=legacy (GCC 16) unless a test says otherwise.

namespace f77i {

using interp_test::Result;
using interp_test::run;

namespace {

struct Direct : interp_test::FileTest {};

} // namespace

// The last record of a file may be shorter than RECL=.
TEST_F(Direct, ShortLastRecord) {
  create("a", "abcdefghABCDEFGH123");
  Result r = run({"CHARACTER*8 C", "INTEGER K(2)",
                  "OPEN (10, FILE='a', ACCESS='DIRECT', RECL=8,\n"
                  "     1 FORM='FORMATTED')", "READ (10, '(A)', REC=3) C",
                  "PRINT *, C, '|'", "READ (10, '(I8)', REC=3) I",
                  "PRINT *, I", "READ (10, '(A)', REC=4, IOSTAT=I) C",
                  "PRINT *, I", "CLOSE (10)",
                  "OPEN (10, FILE='a', ACCESS='DIRECT', RECL=8)",
                  "C = '--------'", "READ (10, REC=3) C", "PRINT *, C",
                  "WRITE (10, REC=5) 'x'", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            " 123     |\n         123\n        5002\n 123-----\n");
  EXPECT_EQ(content("a"), "abcdefghABCDEFGH123" + std::string(13, '\0') +
                          "x" + std::string(7, '\0'));
}

// Positions beyond 2**31; the file has a hole.
TEST_F(Direct, FarRecords) {
  Result r = run({"INTEGER*8 N, M", "OPEN (10, FILE='a',\n"
                  "     1 ACCESS='DIRECT', RECL=1000)", "N = 5000000000_8",
                  "WRITE (10, REC=N) 7", "INQUIRE (10, NEXTREC=M)",
                  "INQUIRE (10, NEXTREC=I)", "PRINT *, M, I",
                  "READ (10, REC=N) J", "READ (10, REC=N - 1) K",
                  "PRINT *, J, K", "READ (10, REC=N + 1, IOSTAT=I)",
                  "PRINT *, I", "CLOSE (10, STATUS='DELETE')", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "           5000000001   705032705\n"
            "           7           0\n        5002\n");
}

// REC * RECL does not fit in 64 bits, or not in a file.
TEST_F(Direct, OverflowingPositions) {
  Result r = run({"INTEGER*8 N", "OPEN (10, FILE='a', ACCESS='DIRECT',\n"
                  "     1 RECL=2147483647)", "N = 9223372036854775807_8",
                  "WRITE (10, REC=N, IOSTAT=I) 1", "PRINT *, I",
                  "READ (10, REC=N, IOSTAT=I) K", "PRINT *, I",
                  "N = N / 2147483647", "WRITE (10, REC=N, IOSTAT=I) 1",
                  "PRINT *, I", "READ (10, REC=N - 1, IOSTAT=I) K",
                  "PRINT *, I", "READ (10, REC=-N, IOSTAT=I) K",
                  "PRINT *, I", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "        5002\n        5002\n        5002\n"
                   "        5002\n        5002\n");
  EXPECT_EQ(content("a"), "");
}

// A long RECL= is no reason for a buffer of that size.
TEST_F(Direct, LongRecordsOfAShortFile) {
  create("a", "12 34");
  Result r = run({"OPEN (10, FILE='a', ACCESS='DIRECT', RECL=2147483647,\n"
                  "     1 FORM='FORMATTED')", "READ (10, '(2I3)', REC=1) I, J",
                  "PRINT *, I, J", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          12          34\n");
}

// After an error the record of a formatted WRITE is as before; an
// unformatted one has the items before the one that does not fit. The
// following statements of gfortran fail or read wrong data.
TEST_F(Direct, FailedWrites) {
  create("a", "abcdefghABCDEFGH");
  Result r = run({"CHARACTER*8 C",
                  "OPEN (10, FILE='a', ACCESS='DIRECT', RECL=8,\n"
                  "     1 FORM='FORMATTED')",
                  "WRITE (10, '(3A)', REC=1, IOSTAT=I) '12', '34', '56789'",
                  "WRITE (10, '(A, I3)', REC=2, IOSTAT=J) '12', 1.5",
                  "READ (10, '(A)', REC=2) C", "PRINT *, I, J, C",
                  "WRITE (10, '(A)', REC=1) 'new'", "CLOSE (10)",
                  "OPEN (10, FILE='a', ACCESS='DIRECT', RECL=8)",
                  "WRITE (10, REC=2, IOSTAT=I) 'XYZ', 'too long'",
                  "PRINT *, I", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          -2        5006 ABCDEFGH\n        5015\n");
  EXPECT_EQ(content("a"), "new     XYZDEFGH");
}

// T, X and records that follow: gfortran misses the start of the next record
// by what X and T skipped.
TEST_F(Direct, MovesAndReversion) {
  create("a", "1234567890abcdefghijABCDEFGHIJ");
  Result r = run({"CHARACTER*3 C(3)", "OPEN (10, FILE='a',\n"
                  "     1 ACCESS='DIRECT', RECL=10, FORM='FORMATTED')",
                  "READ (10, '(3X, A3)', REC=1) C", "PRINT *, C",
                  "READ (10, '(T9, A3)', REC=1) C(1)", "PRINT *, C(1)",
                  "READ (10, '(T11, A3)', REC=1, IOSTAT=I) C(1)",
                  "PRINT *, I", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " 456defDEF\n 90 \n          -1\n");
}

TEST_F(Direct, NewlinesAreCharacters) {
  create("a", "ab\ncd\nef");
  Result r = run({"CHARACTER*4 C", "OPEN (10, FILE='a',\n"
                  "     1 ACCESS='DIRECT', RECL=4, FORM='FORMATTED')",
                  "READ (10, '(A)', REC=1) C", "PRINT *, ICHAR(C(3:3)), C(4:4)",
                  "WRITE (10, '(A)', REC=2) CHAR(10)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          10 c\n");
  EXPECT_EQ(content("a"), "ab\nc\n   ");
}

// RECL= from a variable that is out of range; gfortran takes the low half of
// an INTEGER*8 one.
TEST_F(Direct, WrongLengths) {
  Result r = run({"INTEGER*8 N(4)", "DATA N /0, -1, 2147483648_8, 8/",
                  "DO 10 I = 1, 4",
                  "OPEN (10, FILE='a', ACCESS='DIRECT', RECL=N(I),\n"
                  "     1 IOSTAT=J)", "   10 PRINT *, J",
                  "OPEN (11, FILE='a', RECL=0 * I, IOSTAT=J)", "PRINT *, J",
                  "OPEN (11, FILE='a', ACCESS='DIRECT', IOSTAT=J)",
                  "PRINT *, J", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "        5002\n        5002\n        5002\n"
                   "           0\n        5002\n        5003\n");
}

// An OPEN that asks for something else of the same file changes nothing.
TEST_F(Direct, FailedOpenKeepsTheUnit) {
  for (const char* specs :
       {"RECL=4", "ACCESS='SEQUENTIAL'", "FORM='UNFORMATTED'",
        "ACCESS=S", "ACTION='READ'", "BLANK=S"}) {
    create("a", "12  34  ");
    Result r = run({"CHARACTER*12 S", "S = 'NONE'",
                    "OPEN (10, FILE='a', ACCESS='DIRECT', RECL=4,\n"
                    "     1 FORM='FORMATTED', ACTION='READWRITE')",
                    "K = 5", "IF (.FALSE.) K = 4",
                    std::string("OPEN (10, FILE='a', IOSTAT=I, ") +
                        (specs[0] == 'R' ? "RECL=K" : specs) + ")",
                    "READ (10, '(I2)', REC=2) J", "PRINT *, I .GT. 0, J",
                    "END"});
    EXPECT_EQ(r.error, "") << specs;
    EXPECT_EQ(r.out, " T          34\n") << specs;
  }
}

// REC= may be a function that uses the unit, an item may not.
TEST_F(Direct, FunctionsInRec) {
  create("a", "1 2 3 4 ");
  Result r = run({"OPEN (10, FILE='a', ACCESS='DIRECT', RECL=2,\n"
                  "     1 FORM='FORMATTED')",
                  "READ (10, '(I1)', REC=N(3)) I", "PRINT *, I",
                  "WRITE (10, '(I1)', REC=1) N(2) - 5012", "END",
                  "FUNCTION N(K)",
                  "READ (10, '(I1)', REC=K, IOSTAT=I) N",
                  "IF (I .NE. 0) N = I", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           3\n");
  EXPECT_EQ(content("a"), "9 2 3 4 ");
}

// Two units on one file: each writes only the bytes of its own records, and
// FLUSH lets a unit see those of the other.
TEST_F(Direct, TwoUnitsOnAFile) {
  Result r = run({"OPEN (10, FILE='a', ACCESS='DIRECT', RECL=4)",
                  "DO 10 I = 1, 6", "   10 WRITE (10, REC=I) I", "CLOSE (10)",
                  "OPEN (10, FILE='a', ACCESS='DIRECT', RECL=4)",
                  "OPEN (11, FILE='a', ACCESS='DIRECT', RECL=4)",
                  "READ (11, REC=1) K", "WRITE (11, REC=1) 101",
                  "WRITE (11, REC=5) 105", "WRITE (10, REC=3) 303",
                  "CLOSE (10)", "CLOSE (11)",
                  "OPEN (10, FILE='a', ACCESS='DIRECT', RECL=4)",
                  "OPEN (11, FILE='a', ACCESS='DIRECT', RECL=4)",
                  "READ (10, REC=3) K", "READ (11, REC=6) L",
                  "PRINT *, K, L", "WRITE (10, REC=6) 7", "CALL FLUSH(10)",
                  "CALL FLUSH(11)", "READ (11, REC=6) L", "PRINT *, L",
                  "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "         303           6\n           7\n");
}

// In a variable POSITION= is found when the program runs.
TEST_F(Direct, PositionInAVariable) {
  Result r = run({"CHARACTER*6 P", "P = 'ASIS'",
                  "OPEN (10, FILE='a', ACCESS='DIRECT', RECL=8,\n"
                  "     1 POSITION=P, IOSTAT=I)", "P = 'NULL'",
                  "OPEN (11, FILE='b', FORM='UNFORMATTED', BLANK=P,\n"
                  "     1 IOSTAT=J)", "PRINT *, I, J", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "        5002        5001\n");
}

// The error of the system is reported once.
TEST_F(Direct, WriteErrors) {
  rlimit old;
  ASSERT_EQ(getrlimit(RLIMIT_FSIZE, &old), 0);
  auto handler = std::signal(SIGXFSZ, SIG_IGN);
  rlimit limit = old;
  limit.rlim_cur = 1024;
  ASSERT_EQ(setrlimit(RLIMIT_FSIZE, &limit), 0);
  Result r = run({"OPEN (10, FILE='a', ACCESS='DIRECT', RECL=100000)",
                  "WRITE (10, REC=2, IOSTAT=I) 1", "PRINT *, I",
                  "CLOSE (10, IOSTAT=I)", "PRINT *, I", "END"});
  setrlimit(RLIMIT_FSIZE, &old);
  std::signal(SIGXFSZ, handler);
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          27\n           0\n");
}

// RECL= of formatted sequential units limits a record; a longer line is read
// up to there.
TEST_F(Direct, LengthOfSequentialRecords) {
  create("b", "abcdefghijkl\nsecond\n");
  Result r = run({"CHARACTER*8 C, D", "OPEN (10, FILE='a', RECL=6)",
                  "WRITE (10, '(2A)', IOSTAT=I) 'abc', 'def'",
                  "WRITE (10, '(2A)', IOSTAT=J) 'abc', 'defg'",
                  "PRINT *, I, J", "CLOSE (10)",
                  "OPEN (10, FILE='b', RECL=8)", "READ (10, '(A)') C",
                  "READ (10, '(A)') D", "PRINT *, C, D", "REWIND 10",
                  "READ (10, '(2A)', IOSTAT=I) C, D", "PRINT *, I, C",
                  "READ (10, '(A)') C", "PRINT *, C", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           0          -2\n abcdefghsecond  \n"
                   "          -1 abcdefgh\n ijkl    \n");
}

} // namespace f77i
