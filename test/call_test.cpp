#include <initializer_list>
#include <string>

#include <gtest/gtest.h>

#include <interp_fixture.h>

// Program units, calls and statement functions (ADR-048). What gfortran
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

std::string repeated(int count, const std::string& text) {
  std::string out;
  for (int i = 0; i < count; ++i)
    out += text;
  return out;
}

} // namespace

TEST(Call, Disassembly) {
  EXPECT_EQ(disassembly({"REAL A(4)", "CALL S(A(2), 3)", "END",
                         "SUBROUTINE S(A, N)", "REAL A(N)", "A(N) = N",
                         "END"}),
            "000000     2  ARG_CELL     4 12 12 ; A+4\n"
            "000004     |  CONST_I      3\n"
            "000006     |  STORE_4      16 ; argument\n"
            "000008     |  ARG_CELL     16 4 4 ; argument\n"
            "000012     |  CALL         1 2 ; S\n"
            "000015     |  HALT\n"
            "000016     6  LOADA_I4     1 ; N\n"
            "000018     |  I_TO_R4\n"
            "000019     |  LOADA_I4     1 ; N\n"
            "000021     |  ELEM1        1 ; A\n"
            "000023     |  STOREX_4\n"
            "000024     |  RETURN\n"
            "000025     5  CONST_I      1\n"
            "000027     |  LOADA_I4     1 ; N\n"
            "000029     |  SHAPE        1 ; A\n"
            "000031     |  JUMP         -> 16\n");
}

TEST(Call, OnlyReachableUnitsAreCompiled) {
  Chunk chunk = compile(source({"CALL S", "END", "SUBROUTINE T", "READ *, I",
                                "CALL NOWHERE", "END", "SUBROUTINE S",
                                "END"}));
  ASSERT_EQ(chunk.units.size(), 2U);
  EXPECT_EQ(chunk.units[1].name, "S");
}

TEST(Call, CompileErrors) {
  expect_errors({
      {{"PRINT *, 1", "CALL FOO", "END"},
       "line 2: the procedure 'FOO' is not defined in the file"},
      {{"CALL S", "END", "SUBROUTINE S", "X = F(1)", "END"},
       "line 4: the procedure 'F' is not defined in the file"},
      {{"EXTERNAL G", "CALL S(G)", "END", "SUBROUTINE S(F)", "END"},
       "line 2: the procedure 'G' is not defined in the file"},
      {{"CALL E", "END", "SUBROUTINE S", "ENTRY E", "END"},
       "line 1: a reference to the ENTRY 'E' is not supported yet"},
      {{"CALL S(*10)", "   10 END", "SUBROUTINE S(*)", "RETURN 1", "END"},
       "line 1: the alternate return dummy '*' of 'S' is not supported yet"},
      {{"INTRINSIC COS", "CALL S(COS)", "END", "SUBROUTINE S(F)", "END"},
       "line 2: the intrinsic 'COS' as an argument is not supported yet"},
      {{"F(X) = G(X)", "G(X) = F(X)", "Y = F(1.0)", "END"},
       "line 1: the statement function 'F' refers to itself"},
      {{"CALL S", "END", "SUBROUTINE S", "READ *, I", "END"},
       "line 4: the READ statement is not supported yet"}}, 1);
}

// No more than gfortran -fcheck=recursion allows.
TEST(Call, RecursionIsAnError) {
  expect_errors({
      {{"CALL A(1)", "END", "SUBROUTINE A(I)", "CALL B", "END",
        "SUBROUTINE B", "CALL A(2)", "END"},
       "line 7: recursive call of 'A' (in 'B', called at line 4 of 'A', "
       "called at line 1)"},
      {{"EXTERNAL A", "CALL A(A)", "END", "SUBROUTINE A(F)", "CALL F(F)",
        "END"},
       "line 5: recursive call of 'A' (in 'A', called at line 2)"}}, 70);
}

// gfortran accepts both, and reads some address for the missing one.
TEST(Call, NumberOfArguments) {
  Result r = run({"CALL S(1, 2, 3)", "CALL S(1)", "END",
                  "SUBROUTINE S(I, J)", "PRINT *, I", "CALL T(J)",
                  "IF (I .GT. 1) J = 0", "END", "SUBROUTINE T(J)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           1\n           1\n");
  expect_errors({
      {{"CALL S", "END", "SUBROUTINE S(J)", "J = 1", "END"},
       "line 4: the dummy argument 'J' has no actual argument (in 'S', "
       "called at line 1)"},
      {{"CALL S(1)", "END", "SUBROUTINE S(I, A)", "REAL A(I, *)",
        "A(1, 2) = 1", "END"},
       "line 5: the dummy argument 'A' has no actual argument (in 'S', "
       "called at line 1)"},
      {{"CALL S", "END", "SUBROUTINE S(C)", "CHARACTER*(*) C", "PRINT *, C",
        "END"},
       "line 5: the dummy argument 'C' has no actual argument (in 'S', "
       "called at line 1)"},
      {{"CALL S", "END", "SUBROUTINE S(C)", "CHARACTER*(*) C",
        "C(1:1) = 'A'", "END"},
       "line 5: the dummy argument 'C' has no actual argument (in 'S', "
       "called at line 1)"},
      {{"CALL S", "END", "SUBROUTINE S(N)", "REAL A(N)", "A(1) = 1", "END"},
       "line 4: the dummy argument 'N' has no actual argument (in 'S', "
       "called at line 1)"},
      {{"CALL S", "END", "SUBROUTINE S(F)", "CALL F", "END"},
       "line 4: the dummy procedure 'F' has no actual argument (in 'S', "
       "called at line 1)"}}, 70);
}

TEST(Call, ProceduresAndDataAreNotMixed) {
  expect_errors({
      {{"EXTERNAL F", "CALL S(F)", "END", "SUBROUTINE S(X)", "X = 1", "END",
        "SUBROUTINE F", "END"},
       "line 5: the dummy argument 'X' is a procedure, not a variable (in "
       "'S', called at line 2)"},
      {{"EXTERNAL F", "CALL S(F)", "END", "SUBROUTINE S(X)", "REAL X(3)",
        "X(2) = 1", "END", "SUBROUTINE F", "END"},
       "line 6: the dummy argument 'X' is a procedure, not a variable (in "
       "'S', called at line 2)"},
      {{"CALL S(1.0)", "END", "SUBROUTINE S(X)", "CALL X", "END"},
       "line 4: the actual argument of the dummy procedure 'X' is not a "
       "procedure (in 'S', called at line 1)"},
      {{"EXTERNAL G", "CALL S(G)", "END", "SUBROUTINE S(F)", "INTEGER F",
        "I = F(1)", "END", "SUBROUTINE G", "END"},
       "line 6: the dummy procedure 'F' is 'G', a subroutine, but is "
       "referenced as one of type INTEGER (in 'S', called at line 2)"},
      {{"EXTERNAL G", "CALL S(G)", "END", "SUBROUTINE S(F)",
        "CHARACTER*(*) F", "PRINT *, F(1)", "END", "SUBROUTINE G", "END"},
       "line 6: the actual argument of the dummy procedure 'F' is no "
       "CHARACTER function (in 'S', called at line 2)"}}, 70);
}

// The bytes are taken as they are, but only those of the actual argument.
TEST(Call, NothingOutsideTheActualArgumentIsTouched) {
  Result r = run({"REAL*8 D", "D = 0", "CALL S(D)", "PRINT *, D", "END",
                  "SUBROUTINE S(I)", "INTEGER I(2)", "I(2) = 1072693248",
                  "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "   1.0000000000000000     \n");
  expect_errors({
      {{"INTEGER I(2)", "CALL S(I)", "CALL S(I(2))", "END",
        "SUBROUTINE S(D)", "REAL*8 D", "D = 1", "END"},
       "line 7: the dummy argument 'D' of 8 bytes has an actual argument of "
       "4 (in 'S', called at line 3)"},
      {{"CALL S('ABC')", "END", "SUBROUTINE S(C)", "CHARACTER*4 C",
        "C = 'A'", "END"},
       "line 5: the dummy argument 'C' of 4 bytes has an actual argument of "
       "3 (in 'S', called at line 1)"},
      {{"REAL A(5)", "CALL S(A)", "END", "SUBROUTINE S(A)", "REAL A(10)",
        "A(5) = 1", "I = 6", "A(I) = 1", "END"},
       "line 8: an element of the array 'A' is outside its actual argument "
       "of 20 bytes (in 'S', called at line 2)"},
      {{"REAL A(5)", "CALL S(A, 2)", "END", "SUBROUTINE S(A, N)",
        "REAL A(N, *)", "A(1, 3) = 1", "A(2, 3) = 1", "END"},
       "line 7: an element of the array 'A' is outside its actual argument "
       "of 20 bytes (in 'S', called at line 2)"},
      {{"REAL A(5)", "CALL S(A)", "END", "SUBROUTINE S(A)", "REAL A(10)",
        "PRINT *, A", "END"},
       "line 6: an element of the array 'A' is outside its actual argument "
       "of 20 bytes (in 'S', called at line 2)"}}, 70);
}

// The declared bounds hold as well, but for a last one of 1 or *.
TEST(Call, BoundsOfDummyArrays) {
  expect_errors({
      {{"REAL A(5)", "CALL S(A, 2)", "END", "SUBROUTINE S(A, N)",
        "REAL A(N)", "A(3) = 1", "END"},
       "line 6: subscript 3 of dimension 1 of the array 'A' is outside its "
       "bounds 1:2 (in 'S', called at line 2)"},
      {{"REAL A(5)", "CALL S(A(2))", "END", "SUBROUTINE S(A)", "REAL A(1)",
        "A(4) = 1", "A(5) = 1", "END"},
       "line 7: an element of the array 'A' is outside its actual argument "
       "of 16 bytes (in 'S', called at line 2)"},
      {{"REAL A(5)", "CALL S(A)", "END", "SUBROUTINE S(A)", "REAL A(0:*)",
        "A(0) = 1", "I = -1", "A(I) = 1", "END"},
       "line 8: subscript -1 of dimension 1 of the array 'A' is outside its "
       "bounds 0:* (in 'S', called at line 2)"},
      // the offset of the element would not fit 64 bits
      {{"REAL A(5)", "INTEGER*8 N", "N = 9223372036854775807_8",
        "CALL S(A, N)", "END", "SUBROUTINE S(A, N)", "INTEGER*8 N",
        "REAL A(N, N, -N-1:N)", "A(1, 2, -N-1) = 1", "END"},
       "line 9: an element of the array 'A' is outside its actual argument "
       "of 20 bytes (in 'S', called at line 4)"}}, 70);
}

TEST(Call, AutomaticObjectsThatAreTooLarge) {
  expect_errors({
      {{"CALL S(2000000)", "END", "SUBROUTINE S(N)", "REAL A(N, N)",
        "A(1, 1) = 1", "END"},
       "line 4: the automatic array 'A' is larger than 4294967295 bytes (in "
       "'S', called at line 1)"},
      {{"CALL S(5000000000_8)", "END", "SUBROUTINE S(N)", "INTEGER*8 N",
        "CHARACTER*(N) C", "C = 'A'", "END"},
       "line 5: the length 5000000000 of 'C' is too large (in 'S', called at "
       "line 1)"}}, 70);
}

// gfortran writes into the constant: a crash, or another value from then on.
TEST(Call, ConstantArgumentsKeepTheirValues) {
  Result r = run({"DO 10 I = 1, 2", "   10 CALL S(5, 'abc')", "END",
                  "SUBROUTINE S(I, C)", "CHARACTER*(*) C", "PRINT *, I, C",
                  "I = 9", "C = 'zzz'", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           5 abc\n           5 abc\n");
}

// The standard leaves the order open; gfortran prints 1022.
TEST(Call, OperandsAreEvaluatedLeftToRight) {
  EXPECT_EQ(run({"INTEGER F", "I = 1", "J = (I + F(I))*10 + I", "PRINT *, J",
                 "END", "INTEGER FUNCTION F(I)", "I = I + 1", "F = 100",
                 "END"}).out,
            "        1012\n");
}

TEST(Call, SideEffectsOfFunctions) {
  std::string f = "      COMPLEX FUNCTION F(Z)\n      COMPLEX Z\n"
                  "      Z = Z + 1\n      F = Z\n      END\n";
  // the base of a power that is always 1 is evaluated
  EXPECT_EQ(run(source({"COMPLEX F, Z, W", "Z = 1", "W = F(Z)**0",
                        "PRINT *, W, Z", "END"}) + f).out,
            "             (1.00000000,0.00000000)             "
            "(2.00000000,0.00000000)\n");
  // .AND. does not refer to a function in vain (ADR-047)
  EXPECT_EQ(run({"LOGICAL T, L", "L = N .GT. 0 .AND. T(N)", "PRINT *, L, N",
                 "END", "LOGICAL FUNCTION T(N)", "N = 5", "T = .TRUE.",
                 "END"}).out,
            " F           0\n");
}

// Each pair is a loop on a dummy and the same on a local variable.
TEST(Call, ProcedureChangesADoVariable) {
  Result r = run({"CALL S(J, X)", "DO 10 K = 1, 9, 2",
                  "   10 IF (K .EQ. 3) CALL INC(K)", "Y = 0.0",
                  "DO 20 Y = 1, 6, 1.5", "   20 IF (Y .EQ. 2.5) CALL INCR(Y)",
                  "PRINT *, J, K", "PRINT *, X, Y", "CALL T(J)", "END",
                  "SUBROUTINE S(I, X)", "DO 10 I = 1, 9, 2",
                  "   10 IF (I .EQ. 3) CALL INC(I)", "DO 20 X = 1, 6, 1.5",
                  "   20 IF (X .EQ. 2.5) CALL INCR(X)", "END",
                  "SUBROUTINE INC(I)", "I = I + 1", "END",
                  "SUBROUTINE INCR(X)", "X = X + 0.5", "END",
                  "SUBROUTINE T(I)", "PRINT *, (I, NX(I), I = 1, 7, 2), I",
                  "END", "INTEGER FUNCTION NX(I)", "I = I + 2", "NX = I",
                  "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "          12          12\n"
            "   7.50000000       7.50000000    \n"
            "           1           3           5           7           9"
            "          11          13          15          17\n");
}

// A length is a 32-bit word at run time: more is an error, never cut.
TEST(Call, CharacterLengthsThatAreTooLarge) {
  std::string f = "CHARACTER*(4294967298_8) F";
  for (const Result& r : {
           run({f + "\n      PRINT *, F(1)", "END",
                "CHARACTER*(*) FUNCTION F(I)", "F = 'abcd'", "END"}),
           run({f + "\n      EXTERNAL F\n      CALL S(F)", "END",
                "SUBROUTINE S(G)", "CHARACTER*(*) G", "PRINT *, G(1)", "END",
                "CHARACTER*(*) FUNCTION F(I)", "F = 'abcd'", "END"})}) {
    EXPECT_NE(r.error.find("the CHARACTER length 4294967298 is too large"),
              std::string::npos) << r.error;
    EXPECT_EQ(r.status, 1);
    EXPECT_EQ(r.out, "");
  }
  expect_errors({
      {{"CHARACTER*3 SF", "CHARACTER*(4294967298_8) C", "SF(C) = C(1:4)",
        "PRINT *, SF('qwerty')", "END"},
       "line 4: the CHARACTER length 4294967298 is too large"},
      {{"CHARACTER*(4294967295_8) C", "C = 'A'", "END"},
       "line 2: the CHARACTER length 4294967295 is too large"},
      {{"CALL S('A')", "END", "SUBROUTINE S(C)",
        "CHARACTER*(4294967298_8) C", "C = 'A'", "END"},
       "line 5: the CHARACTER length 4294967298 is too large"}}, 1);
  expect_errors({
      {{"CALL S('A', 4294967298_8)", "END", "SUBROUTINE S(C, N)",
        "INTEGER*8 N", "CHARACTER*(N) C", "C = 'A'", "END"},
       "line 5: the length 4294967298 of 'C' is too large (in 'S', called at "
       "line 1)"},
      {{"CHARACTER*2 F", "PRINT *, F(4294967298_8)", "END", "FUNCTION F(N)",
        "INTEGER*8 N", "CHARACTER*(N) F", "F = 'A'", "END"},
       "line 6: the length 4294967298 of 'F' is too large (in 'F', called at "
       "line 2)"}}, 70);
}

TEST(Call, OutputWithinOutput) {
  Result r = run({"PRINT *, 'a'", "PRINT *, 'b', F(1)", "END",
                  "FUNCTION F(I)", "PRINT *, 'c'", "F = 1", "END"});
  EXPECT_EQ(r.out, " a\n");
  EXPECT_EQ(r.error,
            "line 5: recursive I/O: a function in the list of an output "
            "statement writes output (in 'F', called at line 2)");
  // STOP drops the record, as in gfortran
  r = run({"PRINT *, 'a'", "PRINT *, 'b', F(1)", "END", "FUNCTION F(I)",
           "STOP 3", "END"});
  EXPECT_EQ(r.out, " a\n");
  EXPECT_EQ(r.status, 3);
  // PAUSE writes the records before it, and the open one stays whole
  r = run(source({"PRINT *, 'a'", "PRINT *, 'b', N(1)", "END",
                  "FUNCTION N(I)", "PAUSE", "N = 1", "END"}), "go\n");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " a\n b           1\n");
}

TEST(Call, LocalsAndLabelsBelongToTheirUnit) {
  EXPECT_EQ(run({"ASSIGN 10 TO L", "CALL S", "GO TO L", "   10 PRINT *, 1",
                 "END", "SUBROUTINE S", "ASSIGN 20 TO L", "GO TO L",
                 "   10 PRINT *, 2", "   20 PRINT *, 3", "END"}).out,
            "           3\n           1\n");
}

TEST(Call, Trace) {
  std::string program = source({"CALL S(1)", "END", "SUBROUTINE S(I)",
                                "J = I", "END"});
  Result r = run(program, "", VMOptions{true});
  EXPECT_EQ(r.error, "");
  EXPECT_NE(r.err.find("CALL         1 1 ; S\n"), std::string::npos);
  EXPECT_NE(r.err.find("LOADA_I4     0 ; I\n"), std::string::npos);
}

// The message names the calls, but not thousands of them.
TEST(Call, DeepChainOfCalls) {
  std::string text = "      CALL S1(X)\n      PRINT *, X\n      END\n";
  constexpr int DEPTH = 5000;
  for (int i = 1; i <= DEPTH; ++i) {
    text += "      SUBROUTINE S" + std::to_string(i) + "(X)\n";
    text += "      X = X + 1\n";
    if (i < DEPTH) text += "      CALL S" + std::to_string(i + 1) + "(X)\n";
    text += "      END\n";
  }
  Result r = run(text);
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "   5000.00000    \n");
  text.insert(text.rfind("      END\n"), "      I = 1/I\n");
  r = run(text);
  EXPECT_LT(r.error.size(), 500U);
  EXPECT_NE(r.error.find(", ...)"), std::string::npos);
}

// Twice the units, calls or arguments: twice the code, stack and storage.
TEST(Call, SizeIsLinear) {
  auto chain = [](int count) {
    // each refers twice to the one before: inlined, it would be 2**count
    std::string text = "      F0(X) = X + 1\n";
    for (int i = 1; i <= count; ++i) {
      std::string f = "F" + std::to_string(i - 1) + "(X)";
      text += "      F" + std::to_string(i) + "(X) = " + f + " + " + f + "\n";
    }
    return compile(text + "      Y = F" + std::to_string(count) +
                   "(1.0)\n      END\n");
  };
  EXPECT_LT(chain(2000).code.size(), 2 * chain(1000).code.size());
  EXPECT_LE(chain(2000).stack_size, 2 * chain(1000).stack_size);

  auto arguments = [](int count) {
    std::string text = "      CALL S(1" + repeated(count, ",\n     & 1") +
                       ")\n      END\n      SUBROUTINE S(A";
    for (int i = 0; i < count; ++i)
      text += ",\n     & A" + std::to_string(i);
    text += ")\n";
    for (int i = 0; i < count; ++i)
      text += "      A" + std::to_string(i) + " = 1\n";
    return compile(text + "      END\n");
  };
  EXPECT_LE(arguments(20000).code.size(), 2 * arguments(10000).code.size());
  EXPECT_LE(arguments(20000).storage_size,
            2 * arguments(10000).storage_size);

  // references within arguments do not recurse
  std::string nested = "      INTEGER F\n      I = " +
                       repeated(40, "F(F(F(F(F(F(F(F(F(F(\n     & ") + "1" +
                       repeated(40, "\n     & ))))))))))") +
                       "\n      PRINT *, I\n      END\n"
                       "      INTEGER FUNCTION F(I)\n      F = I + 1\n"
                       "      END\n";
  EXPECT_EQ(run(nested).out, "         401\n");
}

} // namespace f77i
