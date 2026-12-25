#include <initializer_list>
#include <string>

#include <gtest/gtest.h>

#include <interp_fixture.h>
#include <temp_directory.h>

// List-directed READ (ADR-056), beside the programs list_values and
// list_records. Expected values are those of gfortran -std=legacy (GCC 16)
// unless a test says otherwise.

namespace f77i {

using interp_test::Result;
using interp_test::run;
using parser_test::source;

namespace {

struct ReadList : interp_test::FileTest {};

} // namespace

TEST_F(ReadList, StandardInput) {
  Result r = run(source({"READ *, I, X", "READ (*, *) J", "READ (5, *) K, L",
                         "PRINT *, I, X, J, K, L",
                         "READ (*, *, IOSTAT=I) K, L", "PRINT *, I, K, L",
                         "END"}),
                 "1 2.5 rest\n\n3\n4\n5\n6");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           1   2.50000000               3           4"
                   "           5\n          -1           6           5\n");
}

// PAUSE takes the line after those the READs have used.
TEST_F(ReadList, PauseReadsTheSameStream) {
  Result r = run(source({"READ *, I", "PAUSE", "READ *, J", "PRINT *, I, J",
                         "END"}),
                 "1 rest\ngo\n2\n");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out.substr(r.out.size() - 25), "           1           2\n");
}

TEST_F(ReadList, ErrorsWithoutAHandler) {
  struct Case {
    std::string item;
    std::string input;
    std::string error;
  };
  for (const Case& c : std::initializer_list<Case>{
           {"I", "1x 2\n", "'1x' is not an integer"},
           {"J, X", "1 1.5e\n", "'1.5e' is not a number"},
           {"L", "yes\n", "'yes' is not a LOGICAL value"},
           {"Z", "(1.5 2)\n", "'(1.5 2)' is not a COMPLEX value"},
           {"X", std::string(100, 'x') + "\n",
            "'" + std::string(40, 'x') + "...' is not a number"},
           {"I", "1;2\n", "a semicolon does not separate the values of "
                          "list-directed input"},
           {"I", "2147483648\n",
            "an integer is too large for its item of 4 bytes"},
           {"I", "0*1\n", "a repeat count is zero"},
           {"I", "200000001*1\n",
            "a repeat count is larger than 200000000"},
           {"I, X", "2*1\n",
            "a repeated value has another type than its item"},
           {"C", "'a'b\n", "no separator follows a quoted text"},
           {"I", "", "the file has no more records"}}) {
    Result r = run(source({"LOGICAL L", "COMPLEX Z", "CHARACTER C",
                           "READ *, " + c.item, "END"}), c.input);
    EXPECT_EQ(r.error, "line 4: " + c.error);
    EXPECT_EQ(r.status, 70);
  }
}

// The items before an error have their values, and an implied DO ends. In
// gfortran it goes on after the end of the file (-O0: I is 6; -O2: any value),
// since the generated code looks at one bit of the status only.
TEST_F(ReadList, HandledErrors) {
  Result r = run(source({"DIMENSION A(5)", "DATA A /5*-1/",
                         "READ (*, *, ERR=20) (A(I), I = 1, 5)",
                         "   10 PRINT *, 'wrong'", "   20 PRINT *, I, A",
                         "READ (*, *, ERR=10, END=30) (A(I), I = 1, 5)",
                         "GO TO 10", "   30 PRINT *, I, A(1)", "END"}),
                 "1 2 x 4 5\n3\n");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "           4   1.00000000       2.00000000      -1.00000000"
            "      -1.00000000      -1.00000000    \n"
            "           3   3.00000000    \n");
}

// A count beyond the items takes no time. The next READ goes on after the *
// of one that is too large.
TEST_F(ReadList, LargeRepeatCounts) {
  Result r = run(source({"DIMENSION N(3)", "READ *, N", "PRINT *, N",
                         "READ (*, *, IOSTAT=I) N", "READ (*, *, IOSTAT=J) N",
                         "READ (*, *, IOSTAT=K) L", "READ *, L",
                         "PRINT *, I, J, N, K, L", "END"}),
                 "200000000*7\n2000000000*0\n1 2\n2147483648*\n5");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "           7           7           7\n"
            "        5010           0           0           1           2"
            "        5010           5\n");
}

// Values and texts at all places of the buffer, in one line and in many.
TEST_F(ReadList, LongRecords) {
  std::string line;
  std::string lines;
  for (int i = 1; i <= 100000; ++i) {
    line += std::to_string(i) + ",";
    lines += "2*" + std::to_string(i) + "\n";
  }
  create("a", line + "\n" + lines + "'" + lines + "' 1\n8\n");
  Result r = run({"INTEGER N(100000), M(200000)", "CHARACTER*900000 T",
                  "OPEN (10, FILE='a')", "READ (10, *) N, M(1), M(2)",
                  "PRINT *, M(1), M(2)", "BACKSPACE 10",
                  "READ (10, *) M, T, I", "K = 0", "DO 10 J = 1, 100000",
                  "IF (N(J) .NE. J .OR. M(2*J) .NE. J) K = K + 1",
                  "   10 CONTINUE", "L = INDEX(T, '2*100000 ')",
                  "READ (10, *) J", "PRINT *, I, J, K, L", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           1           1\n"
                   "           1           8           0      688888\n");
}

// Statements that stop within a line search the rest of it only once.
TEST_F(ReadList, ManyErrorsInOneLine) {
  std::string line;
  for (int i = 0; i < 300000; ++i)
    line += "1;";
  create("a", line + "\n2\n");
  Result r = run({"OPEN (10, FILE='a')", "K = 0",
                  "   10 READ (10, *, IOSTAT=I) J", "K = K + 1",
                  "IF (I .GT. 0) GO TO 10", "PRINT *, I, J, K", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           0           2      300001\n");
}

TEST_F(ReadList, EmptyItems) {
  Result r = run(source({"CHARACTER C*3", "I = 2", "READ *, C(I:1), J",
                         "PRINT *, J", "CALL S(0)", "READ *, J", "PRINT *, J",
                         "READ (C, *)", "END", "SUBROUTINE S(N)",
                         "INTEGER A(N)", "CHARACTER*2 T(N)", "READ *, A",
                         "READ (T, *, IOSTAT=I) J", "PRINT *, I", "END"}),
                 "'abc' 1\n2\n3\n");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           1\n          -1\n           3\n");
}

TEST_F(ReadList, AFunctionMayNotUseTheUnit) {
  create("a", "1 2\n3 4\n");
  Result r = run({"DIMENSION N(3)", "OPEN (10, FILE='a')",
                  "READ (10, *) I, N(K(1))", "READ (10, *) J",
                  "PRINT *, I, N(3), J", "END", "FUNCTION K(I)",
                  "READ (10, *, IOSTAT=J) L", "PRINT *, J", "K = 3", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "        5021\n           1           2           3\n");
}

// Any character but these separates nothing; libgfortran takes those from
// '\200' on in internal files for the end of the file, and drops a NUL.
TEST_F(ReadList, OtherCharacters) {
  Result r = run({"CHARACTER S*9, T*3", "S = CHAR(255)//CHAR(254)//' 5'",
                  "READ (S, *) T, I", "PRINT *, ICHAR(T(1:1)), T(3:3), I",
                  "S = CHAR(0)//'7'", "READ (S, *, IOSTAT=I) J",
                  "PRINT *, I", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "         255             5\n        5010\n");
}

// Not as libgfortran, which loses the separator after a LOGICAL value of
// more than one character, so that a comma after a blank is a null value and
// a slash does not end the statement; T(1) and F= are null values there.
TEST_F(ReadList, WordsForLogicalValues) {
  Result r = run(source({"LOGICAL L(3), M", "READ *, L", "PRINT *, L",
                         "READ *, L", "PRINT *, L", "READ *, M, I",
                         "PRINT *, M, I", "READ *, L", "PRINT *, L",
                         "READ *, M, I", "PRINT *, M, I", "END"}),
                 "TRUE , FALSE , TRUE\nFALSE/ TRUE\nT" + std::string(99, 'x') +
                 " 5\nF(1) T= T\nTRUE;6\n");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " T F T\n F F T\n T           5\n F T T\n"
                   " T           6\n");
}

// Not as libgfortran, which reads on after a slash at the start of a line.
TEST_F(ReadList, SlashOnALineOfItsOwn) {
  Result r = run(source({"J = 7", "READ *, I, J", "READ *, K",
                         "PRINT *, I, J, K", "END"}),
                 "1\n/5 6\n2\n");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           1           7           2\n");
}

// Not as libgfortran: a missing newline at the end changes no value. There a
// slash or TRUE at the end of the file is -1, and so is 3*.
TEST_F(ReadList, NoNewlineAtTheEnd) {
  for (const char* end : {"", "\n"}) {
    create("a", std::string("1 2/") + end);
    create("b", std::string("TRUE") + end);
    create("c", std::string("3*") + end);
    Result r = run({"LOGICAL L", "OPEN (10, FILE='a')", "OPEN (11, FILE='b')",
                    "OPEN (12, FILE='c')", "K = 3", "READ (10, *) I, J, K",
                    "READ (11, *) L", "READ (12, *) K",
                    "PRINT *, I, J, K, L", "READ (10, *, IOSTAT=I) J",
                    "READ (10, *, IOSTAT=K) J", "PRINT *, I, K", "END"});
    EXPECT_EQ(r.error, "");
    EXPECT_EQ(r.out, "           1           2           3 T\n"
                     "          -1        5008\n");
  }
  // a number that the end cuts off is the end of the file, as there
  create("a", "1 2e");
  Result r = run({"OPEN (10, FILE='a')", "READ (10, *, IOSTAT=I) J, X",
                  "READ (10, *, IOSTAT=K) J", "PRINT *, I, J, K", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          -1           1        5008\n");
}

// Not as libgfortran, which skips the next line, too, after an integer for a
// LOGICAL or COMPLEX item and after a point without digits at the end of a
// line.
TEST_F(ReadList, AnErrorEndsOneLine) {
  create("a", "5\n1\n5\n2\n.\n3\n");
  Result r = run({"LOGICAL L", "COMPLEX Z", "OPEN (10, FILE='a')",
                  "READ (10, *, IOSTAT=I) L", "READ (10, *) J",
                  "PRINT *, I, J", "READ (10, *, IOSTAT=I) Z",
                  "READ (10, *) J", "PRINT *, I, J",
                  "READ (10, *, IOSTAT=I) X", "READ (10, *) J",
                  "PRINT *, I, J", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "        5010           1\n        5010           2\n"
                   "        5010           3\n");
}

// libgfortran keeps the position of the last REWIND or OPEN.
TEST_F(ReadList, PositionForInquire) {
  create("a", "1\n2\n");
  Result r = run({"CHARACTER*12 P", "OPEN (10, FILE='a')", "REWIND 10",
                  "READ (10, *) I", "INQUIRE (10, POSITION=P)", "PRINT *, P",
                  "READ (10, *) I", "INQUIRE (10, POSITION=P)", "PRINT *, P",
                  "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " UNSPECIFIED \n APPEND      \n");
}

} // namespace f77i
