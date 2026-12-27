#include <fstream>
#include <initializer_list>
#include <sstream>
#include <string>

#include <gtest/gtest.h>

#include <interp_fixture.h>
#include <temp_directory.h>

// Execution of the main program (ADR-047). Expected output comes from
// gfortran -std=legacy (GCC 16); run-time errors are f77interpret's own.

namespace f77i {

using interp_test::Result;
using interp_test::run;
using parser_test::source;

namespace {

struct ErrorCase {
  std::initializer_list<std::string> lines;
  const char* error;
};

std::string file_text(const std::string& path) {
  std::ifstream in(path);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

// some write files
struct Programs : testing::TestWithParam<const char*> {
  interp_test::TempDirectory directory;
};

} // namespace

// test/programs/NAME.f with the output of gfortran in NAME.out
TEST_P(Programs, OutputIsGfortrans) {
  std::string path = std::string(F77I_TEST_DIR) + "/programs/" + GetParam();
  std::string program = file_text(path + ".f");
  std::string expected = file_text(path + ".out");
  ASSERT_FALSE(program.empty());
  ASSERT_FALSE(expected.empty());
  Result r = run(program, "", VMOptions{.arguments = {GetParam()}});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, expected);
  EXPECT_EQ(r.status, 0);
}

INSTANTIATE_TEST_SUITE_P(
    VM,
    Programs,
    testing::Values("array_arguments", "array_assignments",
                    "array_constructors", "array_dimensions",
                    "array_expressions", "array_formats",
                    "array_functions",
                    "array_reductions", "array_sections", "arrays",
                    "block_data", "branches",
                    "calls", "character_arguments", "common",
                    "common_blanks", "complex_underflow",
                    "constant_arrays", "constant_constructors",
                    "constructor_order", "conversions",
                    "data", "data_real_subscripts", "dates",
                    "direct_access", "do_loops", "file_units",
                    "format_control", "format_descriptors", "format_reals",
                    "hollerith", "inquire", "integer_constants", "integration",
                    "internal_files", "internal_reads",
                    "intrinsic_arguments", "intrinsic_arrays",
                    "intrinsic_dummies",
                    "intrinsic_expressions", "intrinsic_inquiries",
                    "intrinsic_keywords",
                    "intrinsic_names", "intrinsic_scalars", "intrinsic_text",
                    "intrinsic_values",
                    "items", "linear_solver", "list_records", "list_values",
                    "matrix_products", "operators", "output_status",
                    "parameter_arrays", "random_numbers",
                    "read_fields", "read_records", "reals", "run_time_formats",
                    "section_arguments", "section_data", "section_io",
                    "shared_terminals", "signal_handlers",
                    "statement_functions",
                    "system_files",
                    "system_texts", "table",
                    "unformatted", "unit_characters", "vector_subscripts",
                    "vector_targets", "word_count"),
    [](const testing::TestParamInfo<const char*>& info) {
      return std::string(info.param);
    });

TEST(VM, IntegersWrapAround) {
  EXPECT_EQ(run({"INTEGER*1 B",
                 "INTEGER*8 K",
                 "B = 127",
                 "I = 2147483647",
                 "K = 9223372036854775807_8",
                 "PRINT *, B + B, I + 1, I*I, K + 1, -(-K - 1)",
                 "J = -I - 1",
                 "PRINT *, J/(-1), J - 1, (-K - 1)/(-1)",
                 "END"}).out,
            "   -2 -2147483648           1 -9223372036854775808 "
            "-9223372036854775808\n"
            " -2147483648  2147483647 -9223372036854775808\n");
}

// Constant expressions do not wrap around before the value is used.
TEST(VM, IntegerConstantsAreExact) {
  EXPECT_EQ(run({"INTEGER*8 K",
                 "K = 2147483647 + 1",
                 "I = (2147483647 + 1)/2",
                 "PRINT *, K, I, 2147483647 + 1",
                 "K = -85",
                 "PRINT *, K + (57_1*3_1), K .LT. (57_1*3_1), 57_1*3_1",
                 "END"}).out,
            "           2147483648  1073741824 -2147483648\n"
            "                   86 T  -85\n");
}

// the smallest 128-bit value has no negative
TEST(VM, IntegerConstantsPast127Bits) {
  Result r = run({"INTEGER*8 K",
                  "K=-((-4611686018427387904_8)*4611686018427387904_8*8_8)",
                  "PRINT *,K", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "                    0\n");
}

TEST(VM, Real4ArithmeticIsSinglePrecision) {
  EXPECT_EQ(run({"DOUBLE PRECISION D",
                 "X = 0.1",
                 "Y = 3.0",
                 "D = X*Y",
                 "PRINT *, D, 16777216.0 + X*10 - 16777216.0, D + X",
                 "END"}).out,
            "  0.30000001192092896        0.00000000      "
            "0.40000001341104507     \n");
}

// A branch from the outer loop's body to the shared terminal executes it
// once and goes on with the outer loop (ADR-034).
TEST(VM, SharedTerminal) {
  EXPECT_EQ(run({"N = 0",
                 "DO 10 I = 1, 3",
                 "IF (I .EQ. 2) GO TO 10",
                 "DO 10 J = 1, 2",
                 "   10 N = N + 1",
                 "PRINT *, N, I, J",
                 "END"}).out,
            "           5           4           3\n");
}

// An assigned GO TO to the shared terminal does the same, from each level.
TEST(VM, AssignedGotoToSharedTerminal) {
  EXPECT_EQ(run({"INTEGER L",
                 "ASSIGN 10 TO L",
                 "DO 10 I = 1, 3",
                 "IF (I .EQ. 1) GO TO L",
                 "IF (I .EQ. 2) GO TO L, (20, 10)",
                 "   20 DO 10 J = 1, 2",
                 "N = N + 10",
                 "IF (J .EQ. 1) GO TO L",
                 "DO 10 K = 1, 2",
                 "IF (K .EQ. 1) GO TO L",
                 "N = N + 100",
                 "   10 PRINT *, I, J, N",
                 "PRINT *, I",
                 "END"}).out,
            "           1           0           0\n"
            "           2           0           0\n"
            "           3           1          10\n"
            "           3           2          20\n"
            "           3           2         120\n"
            "           4\n");
}

// The terminal statement branches to itself or into a loop that has ended:
// that loop's iteration is its last.
TEST(VM, SharedTerminalThatBranches) {
  for (const char* jump : {"GO TO 10", "GO TO L"}) {
    EXPECT_EQ(run({"INTEGER L",
                   "ASSIGN 10 TO L",
                   "DO 10 I = 1, 2",
                   "PRINT *, I",
                   "IF (I .EQ. 1) " + std::string(jump),
                   "DO 10 J = 1, 2",
                   "PRINT *, 'J', J",
                   "   10 IF (I .EQ. 5) " + std::string(jump),
                   "END"}).out,
              "           1\n           2\n J           1\n"
              " J           2\n");
  }
  EXPECT_EQ(run({"DO 10 I = 1, 2",
                 "PRINT *, 'I', I",
                 "N = -1",
                 "IF (I .EQ. 1) GO TO 10",
                 "DO 10 J = 1, 2",
                 "PRINT *, 'J', J",
                 "N = 1",
                 "    7 N = N + 1",
                 "   10 IF (N .LT. 0) GO TO 7",
                 "END"}).out,
            " I           1\n I           2\n J           1\n"
            " J           2\n");
}

TEST(VM, DoTripCountIsComputedOnce) {
  EXPECT_EQ(run({"N = 3",
                 "K = 1",
                 "DO 10 I = 1, N, K",
                 "N = 1",
                 "K = 5",
                 "   10 PRINT *, I",
                 "PRINT *, I",
                 "END"}).out,
            "           1\n           2\n           3\n           4\n");
}

// gfortran never leaves this loop; the standard's iteration count is 3.
TEST(VM, DoUpToTheLargestInteger) {
  EXPECT_EQ(run({"DO 10 I = 2147483645, 2147483647",
                 "   10 N = N + 1",
                 "PRINT *, N, I",
                 "END"}).out,
            "           3 -2147483648\n");
}

TEST(VM, LogicalOperatorsStopEarly) {
  EXPECT_EQ(run({"INTEGER A(2)",
                 "I = 3",
                 "IF (I .LE. 2 .AND. A(I) .EQ. 0) PRINT *, 'no'",
                 "IF (I .GT. 2 .OR. A(I) .EQ. 0) PRINT *, 'yes'",
                 "END"}).out,
            " yes\n");
}

TEST(VM, CharacterAssignment) {
  EXPECT_EQ(run({"CHARACTER C*5, D*2",
                 "PRINT *, '[', C, ']'",
                 "C = 'abcde'",
                 "C(2:5) = C(1:4)",
                 "PRINT *, C",
                 "C(1:3) = C(3:5)",
                 "D = C",
                 "C(4:) = 'z'",
                 "PRINT *, C, '|', D, '|', C(4:3), C//D",
                 "END"}).out,
            " [     ]\n aabcd\n bcdz |bc|bcdz bc\n");
}

TEST(VM, UninitializedVariablesAreZero) {
  EXPECT_EQ(run({"LOGICAL L",
                 "CHARACTER*2 C(2)",
                 "COMPLEX Z",
                 "PRINT *, I, X, L, C, '|', Z",
                 "END"}).out,
            "           0   0.00000000     F     |"
            "             (0.00000000,0.00000000)\n");
}

TEST(VM, RankFifteen) {
  EXPECT_EQ(run({"INTEGER A(2,2,2,2,2,2,2,2,2,2,2,2,2,2,2), B(32768)",
                 "I = 2",
                 "A(I,1,1,1,1,1,1,1,1,1,1,1,1,1,1) = 1",
                 "A(1,1,1,1,1,1,1,1,1,1,1,1,1,1,I) = 2",
                 "PRINT *, A(2,1,1,1,1,1,1,1,1,1,1,1,1,1,1)",
                 "PRINT *, A(1,1,1,1,1,1,1,1,1,1,1,1,1,1,2)",
                 "END"}).out,
            "           1\n           2\n");
}

TEST(VM, RuntimeErrors) {
  for (const ErrorCase& c : std::initializer_list<ErrorCase>{
           {{"INTEGER A(3)", "I = 4", "A(I) = 1", "END"},
            "line 3: subscript 4 of dimension 1 of the array 'A' is outside "
            "its bounds 1:3"},
           {{"REAL A(0:3, -2:2)", "J = 3", "X = A(1, J)", "END"},
            "line 3: subscript 3 of dimension 2 of the array 'A' is outside "
            "its bounds -2:2"},
           {{"REAL A(2, 2, 2)", "A(1, 2, K) = 1", "END"},
            "line 2: subscript 0 of dimension 3 of the array 'A' is outside "
            "its bounds 1:2"},
           {{"CHARACTER*5 C", "I = 6", "PRINT *, C(2:I)", "END"},
            "line 3: the substring (2:6) of 'C' is outside its 5 characters"},
           {{"CHARACTER*5 C(2)", "C(1)(I:3) = 'a'", "END"},
            "line 2: the substring (0:3) of 'C' is outside its 5 characters"},
           {{"I = 0", "J =\n     & 5/I", "END"},
            "line 2: integer division by zero"},
           {{"I = 0", "J = I**(-1)", "END"},
            "line 2: integer division by zero (0 to the power -1)"},
           {{"I = 0", "DO 10 J = 1, 5, I", "   10 CONTINUE", "END"},
            "line 2: the step of a DO loop is zero"},
           {{"DO 10 X = 1, 5, Y", "   10 CONTINUE", "END"},
            "line 1: the step of a DO loop is zero"},
           {{"I = -7", "WRITE (I, *) 1", "END"},
            "line 2: -7 is no unit number"},
           {{"IF (N .GT. 0) ASSIGN 10 TO J", "GO TO J", "   10 END"},
            "line 2: the variable of the assigned GO TO holds 0, no label it "
            "may branch to"},
           {{"ASSIGN 5 TO L", "    5 FORMAT (I5)", "GO TO L", "PRINT *, 1",
             "END"},
            "line 3: the variable of the assigned GO TO holds 5, no label it "
            "may branch to"},
           {{"ASSIGN 5 TO L", "IF (N .EQ. 1) THEN", "    5 N = 2", "END IF",
             "GO TO L", "END"},
            "line 5: the variable of the assigned GO TO holds 5, no label it "
            "may branch to"},
           {{"ASSIGN 5 TO L", "GO TO L, (6)", "    5 N = 2", "    6 END"},
            "line 2: the variable of the assigned GO TO holds 5, no label it "
            "may branch to"}}) {
    Result r = run(c.lines);
    EXPECT_EQ(r.error, c.error);
    EXPECT_EQ(r.status, 70);
  }
}

// The record an error interrupts is dropped, those before it are not.
TEST(VM, OutputBeforeARuntimeError) {
  Result r = run({"PRINT *, 'a'", "PRINT *, 'b', 1/N", "END"});
  EXPECT_EQ(r.out, " a\n");
  EXPECT_EQ(r.error, "line 2: integer division by zero");
}

// Part of a long record is already written: its line ends.
TEST(VM, LongRecordBeforeARuntimeError) {
  Result r = run({"INTEGER A(30000)", "PRINT *, A, 1/N", "END"});
  EXPECT_EQ(r.status, 70);
  EXPECT_LT(r.out.size(), 360001U);
  EXPECT_EQ(r.out.find('\n'), r.out.size() - 1);
}

// Division by 1 or -1 is none; the products are exact before rounding.
TEST(VM, ComplexConstantOperands) {
  EXPECT_EQ(run({"COMPLEX C",
                 "C = 1/X",
                 "PRINT *, C/(1., 0.), C/(-1., 0.), C*(1., 0.)",
                 "PRINT *, (.1D0,-3.5)*(1D50,1D-3)",
                 "END"}).out,
            "                    (Inf,0.00000000)"
            "                  (-Inf,-0.00000000)"
            "                           (Inf,NaN)\n"
            "  (1.00000000000000008E+049,-3.50000000000000006E+050)\n");
}

TEST(VM, ComplexToTheConstantZeroIsAConstant) {
  EXPECT_EQ(run({"COMPLEX*16 Z", "Z=(2.D0,3.D0)",
                 "PRINT *,(Z**0)/(0.7D0,0.3D0)",
                 "PRINT *,(Z**0_8)/(0.7D0,0.3D0)", "PRINT *,Z**0*Z",
                 "END"}).out,
            "             (1.2068965517241379,-0.51724137931034486)\n"
            "             (1.2068965517241379,-0.51724137931034486)\n"
            "               (2.0000000000000000,3.0000000000000000)\n");
}

TEST(VM, Stop) {
  struct Case {
    const char* statement;
    const char* err;
    int status;
  };
  for (const Case& c : std::initializer_list<Case>{
           {"STOP", "", 0},
           {"STOP 5", "STOP 5\n", 5},
           {"STOP 0", "STOP 0\n", 0},
           {"STOP 300", "STOP 300\n", 44},
           {"STOP -1", "STOP -1\n", 255},
           {"STOP 'done  '", "STOP done  \n", 0},
           {"STOP ''", "STOP \n", 0},
           {"RETURN", "", 0}}) {
    Result r = run({"PRINT *, 1", c.statement, "PRINT *, 2", "END"});
    EXPECT_EQ(r.out, "           1\n") << c.statement;
    EXPECT_EQ(r.err, c.err) << c.statement;
    EXPECT_EQ(r.status, c.status) << c.statement;
  }
}

TEST(VM, StopNotesFloatingPointExceptions) {
  EXPECT_EQ(run({"X = 1/Y", "STOP", "END"}).err,
            "Note: The following floating-point exceptions are signalling: "
            "IEEE_DIVIDE_BY_ZERO\n");
  EXPECT_EQ(run({"X = 0/Y", "Z = 1E30", "Z = Z*Z", "STOP 2", "END"}).err,
            "Note: The following floating-point exceptions are signalling: "
            "IEEE_INVALID_FLAG IEEE_OVERFLOW_FLAG\nSTOP 2\n");
  EXPECT_EQ(run({"X = 1/Y", "END"}).err, "");
}

TEST(VM, Pause) {
  std::string help =
      "To resume execution, type go.  Other input will terminate the job.\n";
  std::string program = source({"PAUSE 5", "PRINT *, 1", "END"});
  Result go = run(program, "go\n");
  EXPECT_EQ(go.err, "PAUSE 5\n" + help + "RESUMED\n");
  EXPECT_EQ(go.out, "           1\n");
  for (const char* input : {"", "stop\n", "go"}) {
    Result r = run(program, input);
    EXPECT_EQ(r.err, "PAUSE 5\n" + help);
    EXPECT_EQ(r.out, "");
    EXPECT_EQ(r.status, 0);
  }
  EXPECT_EQ(run(source({"PAUSE", "END"})).err, "PAUSE \n" + help);
  EXPECT_EQ(run(source({"PAUSE 'abc'", "END"})).err, "PAUSE abc\n" + help);
}

TEST(VM, Trace) {
  Result r = run(source({"I = 3", "END"}), "", VMOptions{.trace = true});
  EXPECT_EQ(r.err,
            "          [ ]\n"
            "000000     1  CONST_I      3\n"
            "          [ 3 ]\n"
            "000002     |  STORE_4      0 ; I\n"
            "          [ ]\n"
            "000004     |  HALT\n");
}

} // namespace f77i
