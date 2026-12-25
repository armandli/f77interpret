#include <filesystem>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <interp_fixture.h>
#include <temp_directory.h>

// Intrinsics that use the state of the program and the system (ADR-058). What
// gfortran prints is in test/programs (system_*, dates, random_numbers,
// unit_characters); here are the errors and what differs from gfortran.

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
      {{"DIMENSION IA(3)", "CALL SLEEP(IA)", "END"},
       "line 2: argument 1 of 'SLEEP' must not be an array"},
      {{"CALL RANDOM_NUMBER(I)", "END"},
       "line 1: argument 1 of 'RANDOM_NUMBER' must be REAL*4 or *8, not "
       "INTEGER"},
      {{"CALL GETCWD(*9)", "9     END"},
       "line 1: argument 1 of 'GETCWD' must not be a label"},
      {{"EXTERNAL H", "CALL SIGNAL(30, H)", "END"},
       "line 2: a procedure as the handler of a signal is not supported yet"},
      {{"EXTERNAL H", "I = SIGNAL(30, H)", "END"},
       "line 2: a procedure as the handler of a signal is not supported yet"},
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
       "line 1: the handler of SIGNAL must be 0, the default action, or 1, to "
       "ignore the signal, not 2"},
      {{"CALL ALARM(5, -1)", "END"},
       "line 1: the handler of ALARM must be 0, the default action, or 1, to "
       "ignore the signal, not -1"},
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
