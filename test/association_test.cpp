#include <functional>
#include <initializer_list>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <interp_fixture.h>

// EQUIVALENCE (ADR-054), ENTRY and alternate returns (ADR-055). What gfortran
// prints is in test/programs; here are the errors, which are f77interpret's
// own, and what differs from gfortran.

namespace f77i {

using interp_test::compile;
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

void expect_output(
    std::initializer_list<std::string> lines,
    const std::string& out)
{
  Result r = run(lines);
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, out);
}

std::string lines_of(
    int count,
    const std::function<std::string(const std::string&)>& line)
{
  std::string out;
  for (int i = 0; i < count; ++i)
    out += "      " + line(std::to_string(i)) + "\n";
  return out;
}

} // namespace

TEST(Equivalence, CompileErrors) {
  expect_errors({
      // gfortran: Overlapping unequal initializers in EQUIVALENCE
      {{"EQUIVALENCE (I, X)", "DATA I /1/", "DATA X /1.0/", "END"},
       "line 2: DATA gives 'X' and 'I', which share storage, different "
       "values"},
      // the end of an array of characters, zeros
      {{"CHARACTER*1 C(3)", "EQUIVALENCE (I, C(3))",
        "DATA I /0/, C /'X','X','0'/", "END"},
       "line 3: DATA gives 'C' and 'I', which share storage, different "
       "values"},
      // C(2:2) makes the rest of C blank
      {{"CHARACTER*4 C", "EQUIVALENCE (C, I)", "DATA C(2:2) /'A'/, I /1/",
        "END"},
       "line 3: DATA gives 'I' and 'C', which share storage, different "
       "values"},
      {{"DIMENSION A(3), B(2000000000)", "EQUIVALENCE (A(2), B)", "A(1) = 1",
        "END"},
       "line 2: the storage of 'B' exceeds the limit of 4294967295 bytes for "
       "a program"},
      {{"DIMENSION A(3)", "EQUIVALENCE (A(2000000000), B)",
        "A(1) = 1", "END"},
       "line 2: an item of EQUIVALENCE is too far from the start of 'A'"},
      {{"DIMENSION A(600000000), B(600000000)",
        "EQUIVALENCE (A(600000000), B)", "A(1) = 1", "END"},
       "line 2: the storage of EQUIVALENCE A exceeds the limit of 4294967295 "
       "bytes for a program"},
  }, 1);
}

TEST(Equivalence, ValuesInLargeSharedArrays) {
  auto big = [](std::initializer_list<std::string> data) {
    std::vector<std::string> lines{"REAL A(5000000), B(5000000)",
                                   "EQUIVALENCE (A, B)"};
    lines.insert(lines.end(), data);
    lines.push_back("PRINT '(4F4.1)', A(1), A(2), A(4999999), A(5000000)");
    lines.push_back("END");
    std::string text;
    for (const std::string& line : lines)
      text += source({line});
    return run(text);
  };
  // far apart
  Result r = big({"DATA A(1), A(5000000) /1.0, 2.0/",
                  "DATA B(2), B(4999999) /1.0, 3.0/"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " 1.0 1.0 3.0 2.0\n");
  // even elements through one name, odd ones through the other
  r = big({"DATA (A(I), I = 2, 5000000, 2) /2500000*1.0/",
           "DATA (B(I), I = 1, 5000000, 2) /2500000*2.0/"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " 2.0 1.0 2.0 1.0\n");
  // one byte in common, in the last window
  r = big({"DATA (A(I), I = 2, 5000000, 2) /2500000*1.0/",
           "DATA B(5000000) /2.0/"});
  EXPECT_EQ(r.error, "line 3: DATA gives 'B' and 'A', which share storage, "
                     "different values");
  r = big({"DATA A /5000000*1.0/", "DATA B /4999999*1.0, 2.0/"});
  EXPECT_EQ(r.error, "line 3: DATA gives 'B' and 'A', which share storage, "
                     "different values");
}

// gfortran takes the absolute value of an offset below the lower bound.
TEST(Equivalence, ItemsBelowTheLowerBound) {
  expect_output({"DIMENSION A(3), B(3)", "EQUIVALENCE (A(0), B)",
                 "PRINT '(I4)', LOC(B) - LOC(A)", "END"}, "  -4\n");
}

// gfortran accepts the chain only when its groups are in the order in which
// they are joined to the COMMON block.
TEST(Equivalence, BlockDataThroughOtherNames) {
  for (const char* groups : {"(I, K), (L, K)", "(L, K), (I, K)",
                             "(L, M), (M, K), (K, I)"})
    expect_output({"COMMON /B/ I", "PRINT *, I", "END", "BLOCK DATA",
                   "COMMON /B/ I", std::string("EQUIVALENCE ") + groups,
                   "DATA L /5/", "END"}, "           5\n");
}

// gfortran drops all but the first of the values of a repeat count when two
// variables of a group have initial values.
TEST(Equivalence, RepeatedValuesOfSharedStorage) {
  expect_output({"INTEGER M(5), N(2)", "EQUIVALENCE (M(3), N)",
                 "DATA M /5*9/, N(1) /9/", "PRINT '(5I2)', M", "END"},
                " 9 9 9 9 9\n");
}

// The number of trips is computed before the first (F77); gfortran compares
// the variable with the limit, which would end the loop at 3.
TEST(Equivalence, DoVariableChangedThroughItsAlias) {
  expect_output({"EQUIVALENCE (I, J)", "N = 0", "DO 10 I = 1, 3",
                 "N = N + 1", "   10 J = J + 1", "PRINT *, N, I", "END"},
                "           3           7\n");
}

// A bound may ask for the size of a variable whose place is not known yet.
TEST(Equivalence, BoundsThatInquire) {
  expect_output({"COMMON /B/ A(3), B(SIZE(A) + 1), C",
                 "EQUIVALENCE (B(SIZE(A)), D)", "C = 2", "D = 1",
                 "PRINT *, B(3), LOC(C) - LOC(A)", "END"},
                "   1.00000000                       28\n");
}

TEST(Equivalence, ElementsStayInTheirStorage) {
  expect_errors({
      {{"INTEGER A(3), B(2)", "EQUIVALENCE (A(3), B)", "I = 5", "A(I) = 1",
        "END"},
       "line 4: subscript 5 of dimension 1 of the array 'A' is outside its "
       "bounds 1:3"}}, 70);
}

TEST(Equivalence, LayoutIsLinear) {
  auto expect_linear = [](auto program, const char* what) {
    std::string small = program(1500);
    std::string large = program(6000);
    parser_test::expect_linear_time([&] { compile(small); },
                                    [&] { compile(large); }, what);
  };
  expect_linear([](int n) {
    return lines_of(n, [](const std::string& i) {
      return "EQUIVALENCE (V" + i + ", W" + i + "), (W" + i + ", V" +
             std::to_string(std::stoi(i) + 1) + ")";
    }) + "      V0 = 1\n      END\n";
  }, "a chain");
  expect_linear([](int n) {
    return "      DIMENSION A(" + std::to_string(n) + ")\n" +
           lines_of(n, [](const std::string& i) {
             return "EQUIVALENCE (A(" + std::to_string(std::stoi(i) + 1) +
                    "), V" + i + ")";
           }) +
           lines_of(n, [](const std::string& i) {
             return "DATA V" + i + " /1.0/";
           }) + "      DATA A(5) /1.0/\n      A(1) = 1\n      END\n";
  }, "elements of an array with initial values");
  expect_linear([](int n) {
    return lines_of(n, [](const std::string& i) {
      return "COMMON /B/ C" + i;
    }) + lines_of(n, [](const std::string& i) {
      return "EQUIVALENCE (C" + i + ", D" + i + ")";
    }) + "      D1 = 1\n      END\n";
  }, "members of a COMMON block");
}

TEST(Entry, Disassembly) {
  EXPECT_EQ(disassembly({"CALL E(1)", "END", "SUBROUTINE S(X, *)",
                         "RETURN 1", "ENTRY E(I)", "END"}),
            "000000     1  CONST_I      1\n"
            "000002     |  STORE_4      0 ; argument\n"
            "000004     |  ARG_CELL     0 4 4 ; argument\n"
            "000008     |  CALL         2 1 ; E\n"
            "000011     |  HALT\n"
            "000012     4  CONST_I      1\n"
            "000014     |  SET_INDEX\n"
            "000015     |  RETURN\n"
            "000016     5  CONST_I      0\n"
            "000018     |  SET_INDEX\n"
            "000019     |  RETURN\n"
            "000020     3  CLEAR        1 ; S\n"
            "000022     |  COPY_REF     0 2 1 ; X\n"
            "000026     |  JUMP         -> 12\n"
            "000028     5  CLEAR        1 ; S\n"
            "000030     |  COPY_REF     1 3 1 ; I\n"
            "000034     |  JUMP         -> 16\n");
}

TEST(Entry, CompileErrors) {
  expect_errors({
      {{"CALL S(1)", "   10 END", "SUBROUTINE T", "ENTRY S(*)", "END"},
       "line 1: argument 1 of 'S' must be an alternate return: the dummy "
       "argument is '*'"},
      {{"CALL S(*10)", "   10 END", "SUBROUTINE T(*)", "ENTRY S(I)", "END"},
       "line 1: argument 1 of 'S' is an alternate return, but the dummy "
       "argument is 'I'"},
      {{"CALL S(1, 2)", "END", "SUBROUTINE S(I, *)", "END"},
       "line 1: argument 2 of 'S' must be an alternate return: the dummy "
       "argument is '*'"},
  }, 1);
}

// gfortran crashes, or reads whatever is there, for what depends on dummies
// that are not in the list of the ENTRY; a unit that is active may be called
// through another ENTRY without -fcheck=recursion.
TEST(Entry, RunTimeErrors) {
  expect_errors({
      {{"CALL E", "END", "SUBROUTINE S(N)", "DIMENSION V(N)", "RETURN",
        "ENTRY E", "V(1) = 1", "END"},
       "line 7: 'V' cannot be used: its length or bounds depend on a dummy "
       "argument that has no actual argument (in 'E', called at line 1)"},
      {{"CALL S(3)", "CALL E", "END", "SUBROUTINE S(N)", "DIMENSION V(N)",
        "V(3) = 1", "RETURN", "ENTRY E", "PRINT *, SIZE(V)", "END"},
       "line 9: 'V' cannot be used: its length or bounds depend on a dummy "
       "argument that has no actual argument (in 'E', called at line 2)"},
      {{"CALL S(3)", "CALL E", "END", "SUBROUTINE S(N)", "CHARACTER*(N) C",
        "C = 'A'", "RETURN", "ENTRY E", "PRINT *, LEN(C)", "END"},
       "line 9: 'C' cannot be used: its length or bounds depend on a dummy "
       "argument that has no actual argument (in 'E', called at line 2)"},
      {{"CALL S(3)", "CALL E", "END", "SUBROUTINE S(N)", "I = N", "RETURN",
        "ENTRY E", "I = N", "END"},
       "line 8: the dummy argument 'N' has no actual argument (in 'E', called "
       "at line 2)"},
      {{"CALL S", "END", "SUBROUTINE S", "CALL T", "ENTRY E", "END",
        "SUBROUTINE T", "CALL E", "END"},
       "line 8: recursive call of 'E' (in 'T', called at line 4 of 'S', "
       "called at line 1)"},
  }, 70);
}

// All results have room for the longest: gfortran writes past the text of
// the caller.
TEST(Entry, CharacterResultsOfOtherLengths) {
  expect_output({"CHARACTER F*3, G*8", "EXTERNAL F",
                 "PRINT *, F(1), '|', G(1), '|'", "CALL S(F)", "END",
                 "SUBROUTINE S(F)", "CHARACTER*3 F", "PRINT *, F(1)", "END",
                 "CHARACTER*8 FUNCTION G(I)", "CHARACTER*3 F", "ENTRY F(I)",
                 "G = 'abcdefgh'", "END"}, " abc|abcdefgh|\n abc\n");
}

TEST(Entry, UnitReachedOnlyThroughAnEntryGivesValuesToCommon) {
  expect_output({"COMMON /B/ I", "CALL E", "PRINT *, I", "END",
                 "SUBROUTINE S", "COMMON /B/ I", "DATA I /4/", "ENTRY E",
                 "I = I + 1", "END"}, "           5\n");
}

TEST(AlternateReturn, IndexesWithoutALabel) {
  expect_output({"DO 10 I = 0, 3", "CALL S(I, *20)", "PRINT *, I",
                 "GO TO 10", "   20 PRINT *, -I", "   10 CONTINUE", "END",
                 "SUBROUTINE S(I, *, *)", "RETURN I", "END"},
                "           0\n          -1\n           2\n           3\n");
  // the index is not computed without a dummy *
  expect_output({"CALL S(0)", "PRINT *, 'OK'", "END", "SUBROUTINE S(I)",
                 "RETURN 1 / I", "END"}, " OK\n");
}

} // namespace f77i
