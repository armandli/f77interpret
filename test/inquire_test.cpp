#include <string>

#include <gtest/gtest.h>

#include <interp_fixture.h>
#include <temp_directory.h>

// INQUIRE (ADR-053), beside the program inquire. Expected values are those
// of gfortran -std=legacy (GCC 16) unless a test says otherwise.

namespace f77i {

using interp_test::Result;
using interp_test::run;

namespace {

struct Inquiries : interp_test::FileTest {};

} // namespace

TEST_F(Inquiries, StandardUnits) {
  Result r = run({"CHARACTER*8 C(3)", "DO 10 I = 0, 6",
                  "IF (I .GT. 0 .AND. I .LT. 5) GO TO 10",
                  "INQUIRE (I, NAME=C(1), ACTION=C(2), POSITION=C(3))",
                  "PRINT *, C", "   10 CONTINUE", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " stderr  WRITE   ASIS    \n stdin   READ    ASIS    \n"
                   " stdout  WRITE   ASIS    \n");
}

TEST_F(Inquiries, Positions) {
  create("a", "one\ntwo\n");
  Result r = run({"CHARACTER*12 P", "OPEN (10, FILE='a')", "CALL S",
                  "READ (10, '(A)') P", "CALL S", "READ (10, '(A)') P",
                  "CALL S", "BACKSPACE 10", "CALL S", "REWIND 10", "CALL S",
                  "WRITE (10, '(A)') 'x'", "CALL S", "ENDFILE 10", "CALL S",
                  "CLOSE (10)", "OPEN (10, FILE='a', POSITION='REWIND')",
                  "CALL S", "END",
                  "SUBROUTINE S", "CHARACTER*12 P",
                  "INQUIRE (10, POSITION=P)", "PRINT *, P", "END"});
  EXPECT_EQ(r.error, "");
  // gfortran: APPEND for the second one too, it has read the whole file
  EXPECT_EQ(r.out,
            " ASIS        \n UNSPECIFIED \n APPEND      \n UNSPECIFIED \n"
            " REWIND      \n APPEND      \n APPEND      \n REWIND      \n");
}

// The end of an empty file is not its start.
TEST_F(Inquiries, PositionAfterTheEnd) {
  for (const char* form : {"FORMATTED", "UNFORMATTED"}) {
    bool formatted = form[0] == 'F';
    Result r = run({"CHARACTER*12 P",
                    "OPEN (10, STATUS='SCRATCH', FORM='" + std::string(form) +
                        "')",
                    formatted ? "READ (10, '(A)', IOSTAT=I) P"
                              : "READ (10, IOSTAT=I) P",
                    "INQUIRE (10, POSITION=P)", "PRINT *, P", "END"});
    EXPECT_EQ(r.error, "");
    EXPECT_EQ(r.out, " APPEND      \n") << form;
  }
}

// The subscripts of the variables are evaluated once, before the statement;
// what they get does not depend on the order. gfortran has the new I.
TEST_F(Inquiries, TargetsAreFoundFirst) {
  Result r = run({"INTEGER A(3)", "DATA A /7, 8, 9/", "I = 1",
                  "OPEN (2, FILE='a')", "INQUIRE (2, NUMBER=I, RECL=A(I))",
                  "PRINT *, I, A", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "           2  2147483647           8           9\n");
}

// A function in a statement for the unit may ask for it, also in INQUIRE.
TEST_F(Inquiries, BusyUnits) {
  Result r = run({"LOGICAL L", "OPEN (10, FILE='a')",
                  "WRITE (10, '(I3)') N(10)", "INQUIRE (N(10), OPENED=L)",
                  "PRINT *, L", "END",
                  "FUNCTION N(K)", "INQUIRE (K, NUMBER=N)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " T\n");
  EXPECT_EQ(content("a"), " 10\n");
}

TEST_F(Inquiries, FilesByIdentity) {
  create("a", "");
  std::filesystem::create_symlink("a", "link");
  std::filesystem::create_directory("dir");
  Result r = run({"LOGICAL L", "CHARACTER*4 C", "OPEN (12, FILE='a')",
                  "OPEN (11, FILE='link')",
                  "INQUIRE (FILE='./link', NUMBER=N, NAME=C)",
                  "PRINT *, N, C", "INQUIRE (FILE='dir', EXIST=L)",
                  "PRINT *, L", "CLOSE (11, STATUS='DELETE')",
                  "INQUIRE (FILE='link', EXIST=L)", "PRINT *, L",
                  "INQUIRE (FILE='a', NUMBER=N)", "PRINT *, N", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          11 link\n T\n F\n          12\n");
}

// Targets of kinds that hold less than the value.
TEST_F(Inquiries, SmallTargets) {
  Result r = run({"INTEGER*1 I1", "INTEGER*2 I2", "LOGICAL*1 L1",
                  "LOGICAL*8 L8", "CHARACTER*2 C, D(2)*12",
                  "OPEN (300, FILE='a')",
                  "INQUIRE (300, NUMBER=I1, RECL=I2, EXIST=L1, OPENED=L8,\n"
                  "     1 FORM=C, ACCESS=D(2)(2:4))", "PRINT *, I1, I2, L1, L8",
                  "PRINT *, C, D(2)(2:4)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "   44     -1 T T\n FOSEQ\n");
}

} // namespace f77i
