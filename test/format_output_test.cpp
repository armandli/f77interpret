#include <chrono>
#include <initializer_list>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <format_code.h>
#include <interp_fixture.h>

// Formatted output and internal files (ADR-051). What programs print is in
// test/programs (format_*, internal_files, run_time_formats, output_status,
// table); here are the format walker, the code and the errors.

namespace f77i {

using interp_test::disassembly;
using interp_test::Result;
using interp_test::run;
using parser_test::source;

namespace {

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

// the widths of the first count items a walk meets, 0 where the format ends
std::vector<int> walk(const char* spec, int count) {
  FormatCode code{std::string_view(spec)};
  EXPECT_EQ(code.error, "");
  FormatWalker walker;
  walker.start(code);
  std::vector<int> widths;
  for (int i = 0; i < count; ++i) {
    const FormatItem* item = walker.next();
    widths.push_back(item == nullptr ? 0 : item->width);
    if (item == nullptr) walker.revert();
  }
  return widths;
}

} // namespace

TEST(FormatWalker, RepeatsAndReversion) {
  EXPECT_EQ(walk("(I1,2I2)", 8), (std::vector{1, 2, 2, 0, 1, 2, 2, 0}));
  EXPECT_EQ(walk("(I1,2(I2,I3))", 11),
            (std::vector{1, 2, 3, 2, 3, 0, 2, 3, 2, 3, 0}));
  // the last group that is not within another, with its count
  EXPECT_EQ(walk("(3(I1),2(I2,2(I3)),I4)", 20),
            (std::vector{1, 1, 1, 2, 3, 3, 2, 3, 3, 4, 0, 2, 3, 3, 2, 3, 3,
                         4, 0, 2}));
}

TEST(FormatCode, TextWithoutQuotes) {
  FormatCode code(std::string_view("('it''s',\"a\"\"b\",3Hx'y,I5) rest"));
  EXPECT_EQ(code.error, "");
  EXPECT_EQ(code.text, "it'sa\"bx'y");
  EXPECT_TRUE(code.is_from("('it''s',\"a\"\"b\",3Hx'y,I5) other"));
  EXPECT_FALSE(code.is_from("('it''s',\"a\"\"b\",3Hx'y,I6)"));
  EXPECT_FALSE(FormatCode(std::string_view("(I5")).is_from("(I5)"));
  EXPECT_FALSE(FormatCode().is_from("(I5)"));
}

TEST(FormatOutput, Code) {
  EXPECT_EQ(disassembly({"CHARACTER*8 C", "WRITE (C, 10, ERR=20) I",
                         "   10 FORMAT (I5)", "   20 END"}),
            "000000     2  REF_S        0 8 ; C\n"
            "000003     |  FORMAT       0 ; (I5)\n"
            "000005     |  INTERNAL\n"
            "000006     |  OUT_BEGIN    2\n"
            "000008     |  LOAD_I4      8 ; I\n"
            "000010     |  OUT_I        4\n"
            "000012     |  OUT_END\n"
            "000013     |  JUMP_ERROR   -> 15\n"
            "000015     4  HALT\n");
}

// With IOSTAT= the format is looked up while a Ref fills the value stack: a
// handler that uses slots above it writes past its end (seen with ASan).
TEST(FormatOutput, FormatInAnArray) {
  Result r = run({"INTEGER F(2)", "DATA F /4H('HI, 4H')  /",
                  "WRITE (*, F)", "WRITE (*, F, IOSTAT=K)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "HI\nHI\n");
  r = run({"CHARACTER*4 F(2)", "DATA F /'(''HI', ''')  '/", "PRINT F",
           "END"});
  EXPECT_EQ(r.out, "HI\n");
  r = run({"CHARACTER*4 C(2)", "WRITE (C, 10)", "PRINT *, C",
           "   10 FORMAT ('HI'/'HO')", "END"});
  EXPECT_EQ(r.out, " HI  HO  \n");
}

TEST(FormatOutput, Errors) {
  expect_errors({
      {{"PRINT '(I5, F5.1)', 1, 2", "END"},
       "line 1: the edit descriptor F5.1 does not take an INTEGER item"},
      {{"PRINT '(I5)', 1.5", "END"},
       "line 1: the edit descriptor I5 does not take a REAL item"},
      {{"PRINT '(F5.1)', .TRUE.", "END"},
       "line 1: the edit descriptor F5.1 does not take a LOGICAL item"},
      {{"PRINT '(E9.2E2)', 'a'", "END"},
       "line 1: the edit descriptor E9.2E2 does not take a CHARACTER item"},
      {{"PRINT '(E10)', 1.0", "END"},
       "line 1: the scale factor 0 is out of range for the edit descriptor "
       "E10"},
      {{"PRINT '(5PE10.3)', 1.0", "END"},
       "line 1: the scale factor 5 is out of range for the edit descriptor "
       "E10.3"},
      {{"PRINT '(1X)', 1", "END"},
       "line 1: the format has no edit descriptor for an item of the output "
       "list"},
      {{"PRINT 10", "   10 FORMAT (I2.5)", "END"},
       "line 1: the edit descriptor I2.5 has more digits than its width"},
      {{"CHARACTER*5 C", "WRITE (C, '(I9)') 1", "END"},
       "line 2: the output does not fit in the record"},
      {{"CHARACTER*5 C", "WRITE (C, '(I2)') 1, 2", "END"},
       "line 2: the output has more records than the internal file"},
      {{"CALL S(1.0, 0)", "END", "SUBROUTINE S(X, N)", "CHARACTER*4 C(N)",
        "WRITE (C, '()')", "END"},
       "line 5: the output has more records than the internal file (in 'S', "
       "called at line 1)"},
      {{"CHARACTER*5 C", "I = 9", "WRITE (C(2:I), '(I1)') 1", "END"},
       "line 3: the substring (2:9) of 'C' is outside its 5 characters"},
      {{"CHARACTER*9 C", "C = '(I5'", "WRITE (*, C) 1", "END"},
       "line 3: unexpected end of the format (missing ')')"},
      {{"CHARACTER*9 C", "C = ' '", "WRITE (*, C) 1", "END"},
       "line 3: a format must start with '('"},
      {{"ASSIGN 10 TO I", "WRITE (*, I) 1", "   10 END"},
       "line 2: the format variable holds 10, no label of a FORMAT "
       "statement"},
      {{"LUN = 7", "WRITE (LUN, '(I5)') 1", "END"},
       "line 2: output to unit 7 is not supported yet"}}, 70);
}

// Records before the one with the error are written.
TEST(FormatOutput, OutputBeforeAnError) {
  Result r = run({"PRINT '(I2/I2,F5.1)', 1, 2, 3", "END"});
  EXPECT_EQ(r.out, " 1\n");
  r = run({"PRINT '(I2, $)', 1", "PRINT '(I2, F5.1)', 2, 3", "END"});
  EXPECT_EQ(r.out, " 1");
  EXPECT_EQ(r.status, 70);
  // a record that a handled error left open is never ended
  r = run({"PRINT *, 1", "WRITE (*, '(I2, F5.1)', ERR=10) 2, 3",
           "   10 END"});
  EXPECT_EQ(r.out, "           1\n");
  EXPECT_EQ(r.status, 0);
}

// libgfortran drops a text that follows an A without a width or a comma
TEST(FormatOutput, TextAfterA) {
  Result r = run({"PRINT 10, 'pqr'", "   10 FORMAT (A' units')", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "pqr units\n");
}

// ERR= alone does not take the end of a file or a record.
TEST(FormatOutput, ErrorsThatErrDoesNotTake) {
  Result r = run({"CHARACTER*5 C", "WRITE (C, '(I9)', ERR=10) 1",
                  "   10 END"});
  EXPECT_EQ(r.error, "line 2: the output does not fit in the record");
}

TEST(FormatOutput, WithinOutput) {
  Result r = run({"WRITE (*, '(I3)', IOSTAT=I) N(1)", "PRINT *, I", "END",
                  "FUNCTION N(I)", "WRITE (*, '(I3)', IOSTAT=N) I", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "***\n           0\n");
  r = run({"WRITE (*, '(I3)', IOSTAT=I) N(1)", "END", "FUNCTION N(I)",
           "WRITE (*, '(I3)') I", "N = 1", "END"});
  EXPECT_EQ(r.error,
            "line 4: recursive I/O: a function in the list of an output "
            "statement writes output (in 'N', called at line 1)");
}

TEST(FormatOutput, HugeFields) {
  Result r = run({"CHARACTER*5 C", "WRITE (C, '(I2000000000)', IOSTAT=I) 1",
                  "WRITE (C, '(1000000000X, I1)', IOSTAT=J) 1",
                  "WRITE (C, '(T2000000000, TL2000000000, I1)', IOSTAT=K) 1",
                  "PRINT *, I, J, K, C", "END"});
  EXPECT_EQ(r.out, "          -2          -2           0 1    \n");
  // past the longest record
  r = run({"WRITE (*, '(2147483647X, 2147483647X, A)', IOSTAT=I) 'a'",
           "PRINT *, I", "END"});
  EXPECT_EQ(r.out, "          -2\n");
}

// A format in a variable is parsed again only when it changes.
TEST(FormatOutput, RunTimeFormatInALoop) {
  auto start = std::chrono::steady_clock::now();
  Result r = run({"CHARACTER*7000 F", "CHARACTER*9 C", "F = '('",
                  "DO 10 I = 1, 2000", "   10 F(3*I-1:3*I+1) = '1X,'",
                  "F(6002:) = 'TL2000, I3)'", "DO 20 I = 1, 1000",
                  "   20 WRITE (C, F, IOSTAT=J) I",
                  "PRINT *, J", "END"});
  std::chrono::duration<double> time =
      std::chrono::steady_clock::now() - start;
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           0\n");
  EXPECT_LT(time.count(), 10.0);
}

} // namespace f77i
