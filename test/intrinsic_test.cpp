#include <initializer_list>
#include <string>

#include <gtest/gtest.h>

#include <interp_fixture.h>

// Intrinsic functions and subroutines (ADR-050). What gfortran prints is in
// test/programs (intrinsic_*); here are the errors, the code, and what
// differs from gfortran.

namespace f77i {

using interp_test::compile;
using interp_test::disassembly;
using interp_test::Result;
using interp_test::run;
using parser_test::expect_linear_time;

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

// statement in lines of 72 columns
std::string wrapped(std::string statement) {
  std::string out;
  statement = "      " + statement;
  while (statement.size() > 72) {
    out += statement.substr(0, 72) + "\n";
    statement = "     &" + statement.substr(72);
  }
  return out + statement + "\n";
}

std::string repeated(int count, const std::string& text) {
  std::string out;
  for (int i = 0; i < count; ++i)
    out += text;
  return out;
}

} // namespace

// Frequent functions have opcodes, the others are natives.
TEST(Intrinsic, Disassembly) {
  std::string code = disassembly({"DIMENSION A(4)",
                                  "X = SQRT(ABS(X)) + MAX(X, Y, 2.0)",
                                  "I = MOD(I, 3) + IAND(I, 7)",
                                  "Y = SIN(X)",
                                  "I = SIZE(A)",
                                  "S = SUM(A)",
                                  "END"});
  for (const char* part :
       {" SQRT_R4\n", " ABS_R4\n", " MAX_R4\n", " MOD_I\n", " AND_I\n",
        " ; SIN REAL\n", " CONST_I      4\n", " ARRAY_DATA   0 ; A\n",
        " ; SUM REAL\n"})
    EXPECT_NE(code.find(part), std::string::npos) << part << code;
  EXPECT_NE(disassembly({"CALL S(A, 1)", "END", "SUBROUTINE S(A, N)",
                         "REAL A(N, *)", "I = SIZE(A, 1)", "END"})
                .find(" BOUND        0 size ; A\n"), std::string::npos);
}

TEST(Intrinsic, ConstantReferencesAreFolded) {
  EXPECT_EQ(disassembly({"X = SQRT(2.0) + MAX(1, 2, 3) + INDEX('AB', 'B')",
                         "END"}),
            "000000     1  CONST_R4     6.41421366\n"
            "000002     |  STORE_4      0 ; X\n"
            "000004     |  HALT\n");
}

// gfortran rejects them; here they are computed as at run time
TEST(Intrinsic, ConstantsOutsideTheDomain) {
  Result r = run({"PRINT *, ASIND(2.5D0), ATANH(1D0)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "                       NaN                  Infinity\n");
}

TEST(Intrinsic, CompileErrors) {
  expect_errors({
      {{"DIMENSION A(3)", "X = NORM2(A)", "END"},
       "line 2: the intrinsic function 'NORM2' is not supported yet"},
      {{"DIMENSION A(2, 3)", "PRINT *, SUM(A, 1)", "END"},
       "line 2: a dimension or mask in 'SUM' is not supported yet"},
      {{"DIMENSION A(2, 3)", "PRINT *, UBOUND(A)", "END"},
       "line 2: 'UBOUND' without a dimension is not supported yet"},
      {{"DIMENSION A(2, 3)", "PRINT *, SIZE(A, 3)", "END"},
       "line 2: the array 'A' has no dimension 3"},
      {{"CALL S(X)", "END", "SUBROUTINE S(A)", "DIMENSION A(2, *)",
        "PRINT *, UBOUND(A, 2)", "END"},
       "line 5: the last dimension of the assumed-size array 'A' has no "
       "upper bound"},
  }, 1);
}

// The parser leaves the type of TRANSFER UNKNOWN; each context then takes
// only the types it takes from another reference (gfortran rejects all of
// these).
TEST(Intrinsic, TypesTheParserDoesNotKnow) {
  static const struct {
    const char* statement;
    const char* error;
  } CASES[] = {
    {"J = INDEX(C, 'A', 1)", "argument 3 of INDEX must be LOGICAL, not "
                             "INTEGER"},
    {"C = TRANSFER(Z, Z)", "cannot convert COMPLEX*16 to CHARACTER*4"},
    {"X = TRANSFER(L, L)", "cannot convert LOGICAL to REAL"},
    {"I = INT(1, TRANSFER(1.0, 1.0))",
     "KIND argument of INT must be INTEGER, not REAL"},
    {"I = INT(1, TRANSFER(3, 1))", "invalid kind 3 for INTEGER in INT"},
    {"C = CHAR(65, TRANSFER(2, 1))",
     "invalid kind 2 for CHARACTER in CHAR"},
    {"CALL FLUSH('A')",
     "argument 1 of 'FLUSH' must be INTEGER, not CHARACTER*1"},
    {"CALL FLUSH(TRANSFER(Z, Z))",
     "argument 1 of 'FLUSH' must be INTEGER, not COMPLEX*16"},
    {"IF (TRANSFER(Z, Z)) I = 1", "a condition must be LOGICAL, not "
                                  "COMPLEX*16"},
    {"IF (TRANSFER(1, 1)) GO TO 9", "a condition must be LOGICAL, not "
                                    "INTEGER"},
    {"L = TRANSFER(Z, Z) .LT. TRANSFER(Z, Z)",
     "operands of operator '.LT.' are COMPLEX*16/COMPLEX*16"},
    {"L = C .EQ. TRANSFER(1, 1)",
     "operands of operator '.EQ.' are CHARACTER*4/INTEGER"},
    {"L = L .AND. TRANSFER(Z, Z)",
     "operands of operator '.AND.' are LOGICAL/COMPLEX*16"},
    {"C = C // TRANSFER(Z, Z)",
     "operands of operator '//' are CHARACTER*4/COMPLEX*16"},
    {"X = X + TRANSFER(L, L)",
     "operands of operator '+' are REAL/LOGICAL"},
    {"L = .NOT. TRANSFER(Z, Z)",
     "operand of unary operator '.NOT.' is COMPLEX*16"},
    {"X = -TRANSFER(L, L)", "operand of unary operator '-' is LOGICAL"},
    {"GO TO (9, 9) TRANSFER(Z, Z)",
     "computed GO TO index must be INTEGER, not COMPLEX*16"},
    {"IF (TRANSFER(Z, Z)) 9, 9, 9",
     "arithmetic IF expression must be INTEGER or REAL, not COMPLEX*16"},
    {"X = SIN(TRANSFER(Z, Z)) + BESSEL_JN(TRANSFER(Z, Z), 1.0)",
     "argument 1 of BESSEL_JN must be INTEGER, not COMPLEX*16"},
    {"X = CMPLX(TRANSFER(Z, Z), 1.0)",
     "a second argument of CMPLX is not allowed when the first is COMPLEX"},
    {"I = MOD(TRANSFER(1, 1), TRANSFER(1.0, 1.0))",
     "arguments of MOD must have the same type"},
    {"I = IAND(1, TRANSFER(1_8, 1_8))",
     "arguments of IAND must have the same type and kind"},
    {"I = IA(TRANSFER(Z, Z))",
     "a subscript must be INTEGER or REAL, not COMPLEX*16"},
    {"C = C(TRANSFER(X, X):)",
     "substring start index must be INTEGER, not REAL"},
    {"C = C(1:TRANSFER(Z, Z))",
     "substring end index must be INTEGER, not COMPLEX*16"},
    {"DO 9 I = 1, TRANSFER(Z, Z)",
     "a DO parameter must be INTEGER or REAL, not COMPLEX*16"},
    {"PRINT *, (I, I = TRANSFER(L, L), 2)",
     "a DO parameter must be INTEGER or REAL, not LOGICAL"},
    {"STOP TRANSFER(Z, Z)",
     "STOP code must be INTEGER or CHARACTER, not COMPLEX*16"},
    {"WRITE(TRANSFER(Z, Z), *) 1", "UNIT must be INTEGER, not COMPLEX*16"},
    {"X = SF(TRANSFER(Z, Z))",
     "type mismatch in argument 1 of statement function 'SF': passed "
     "COMPLEX*16 to REAL"},
    {"CALL EXIT(TRANSFER(Z, Z))",
     "argument 1 of 'EXIT' must be INTEGER, not COMPLEX*16"},
  };
  for (const auto& c : CASES) {
    Result r = run({"COMPLEX*16 Z", "CHARACTER*4 C", "LOGICAL L",
                    "DIMENSION IA(3)", "SF(A) = A", c.statement,
                    "9     CONTINUE", "END"});
    EXPECT_EQ(r.error, std::string("line 6: ") + c.error) << c.statement;
    EXPECT_EQ(r.status, 1);
  }
}

// REAL*8 AMAX1: gfortran gives the first reference of a unit the declared
// type, so that a REAL value goes where one of the declared type may.
TEST(Intrinsic, DeclaredTypeOfAName) {
  Result r = run({"INTEGER AMAX1", "X = 2", "GO TO (1, 2) AMAX1(X, 1.0)",
                  "1     PRINT *, 1", "2     PRINT *, 2", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           2\n");
  r = run({"REAL*8 AMAX1", "X = 2", "GO TO (1, 1) AMAX1(X, 1.0)",
           "1     CONTINUE", "END"});
  EXPECT_EQ(r.error,
            "line 3: computed GO TO index must be INTEGER, not REAL");
}

// the parser cannot fold these KIND arguments
TEST(Intrinsic, KindFoundByTheCompiler) {
  Result r = run({"INTEGER*8 K",
                  "PRINT *, REAL(0.1D0, TRANSFER(8, 1)), "
                  "KIND(INT(1, TRANSFER(8, 1)))",
                  "K = INT(5000000000_8, INT(8, TRANSFER(8, 1)))",
                  "PRINT *, K, CHAR(65, TRANSFER(1, 1))",
                  "CALL FLUSH", "CALL FLUSH(6)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "  0.10000000000000001                8\n"
                   "           5000000000 A\n");
}

TEST(Intrinsic, RuntimeErrors) {
  expect_errors({
      {{"I = 0", "PRINT *, MOD(5, I)", "END"},
       "line 2: integer division by zero"},
      {{"I = -2", "PRINT *, REPEAT('A', I)", "END"},
       "line 2: the number of copies in REPEAT is negative (-2)"},
      {{"DIMENSION A(2, 3)", "I = 3", "PRINT *, SIZE(A, I)", "END"},
       "line 3: the array 'A' has no dimension 3"},
  }, 70);
}

TEST(Intrinsic, SubroutinesThatEndTheProgram) {
  Result r = run({"PRINT *, 1", "X = 0", "Y = 1/X", "CALL EXIT(259)",
                  "PRINT *, 2", "END"});
  EXPECT_EQ(r.out, "           1\n");
  EXPECT_EQ(r.err, "");
  EXPECT_EQ(r.status, 3);
  r = run({"PRINT *, 1", "CALL ABORT", "END"});
  EXPECT_EQ(r.out, "           1\n");
  EXPECT_EQ(r.err, "\nProgram aborted.\n");
  EXPECT_EQ(r.status, 134);
}

// as gfortran prints them; STOP names the exceptions
TEST(Intrinsic, ExceptionsAtStop) {
  Result r = run({"X = -1", "Y = SQRT(X)", "Z = LOG(X + 1)", "STOP", "END"});
  EXPECT_EQ(r.err, "Note: The following floating-point exceptions are "
                   "signalling: IEEE_INVALID_FLAG IEEE_DIVIDE_BY_ZERO\n");
}

TEST(Intrinsic, Time) {
  Result r = run({"REAL T(2)", "INTEGER*8 K, L", "LOGICAL A, B",
                  "CALL CPU_TIME(X)",
                  "Y = ETIME(T)", "CALL SYSTEM_CLOCK(I, J, M)",
                  "CALL SYSTEM_CLOCK(K, L)",
                  "A = X .GE. 0 .AND. Y .EQ. T(1) + T(2)",
                  "B = I .GE. 0 .AND. K .GT. 0 .AND. TIME() .GT. 1700000000",
                  "PRINT *, A, B, J, M, L", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " T T        1000  2147483647           1000000000\n");
}

// The kind of the count is the smallest of all arguments, REAL ones included.
TEST(Intrinsic, KindOfSystemClock) {
  Result r = run({"REAL*8 D, E", "INTEGER*8 K, L", "INTEGER*2 N",
                  "CALL SYSTEM_CLOCK(COUNT_RATE=X)",
                  "CALL SYSTEM_CLOCK(K, Y)",
                  "CALL SYSTEM_CLOCK(COUNT_RATE=Z, COUNT_MAX=K)",
                  "CALL SYSTEM_CLOCK(COUNT_RATE=D)",
                  "CALL SYSTEM_CLOCK(L, E, L)",
                  "PRINT '(5F13.1)', X, Y, Z, D, E", "PRINT *, K, L",
                  "CALL SYSTEM_CLOCK(COUNT_RATE=D, COUNT_MAX=I)",
                  "PRINT '(F13.1)', D", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "       1000.0       1000.0       1000.0 1000000000.0 "
            "1000000000.0\n"
            "           2147483647  9223372036854775807\n"
            "       1000.0\n");
  // no clock for small kinds
  r = run({"INTEGER*1 K", "INTEGER*2 L", "CALL SYSTEM_CLOCK(I, K, J)",
           "PRINT *, I, K, J", "CALL SYSTEM_CLOCK(K, X)", "PRINT *, K, X",
           "CALL SYSTEM_CLOCK(L)", "PRINT *, L", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "      -32767    0           0\n"
                   " -127   0.00000000    \n -32767\n");
}

// The folded values are the ones of 100 bits; zeros have the signs of
// gfortran's.
TEST(Intrinsic, HalfTurnsAtRunTime) {
  Result r = run({"DOUBLE PRECISION D", "DO 1 I = -4, 4", "D = I * 0.5D0",
                  "X = D", "1     PRINT '(4F5.1)', SINPI(D), "
                  "COSPI(D), SINPI(X), COSPI(X)", "D = 1D300",
                  "PRINT *, SINPI(D), COSPI(D), TANPI(D)", "D = 0.5D0",
                  "PRINT *, TANPI(D), TANPI(-D), ASINPI(D * 2)",
                  "PRINT *, ATANPI(D / D), ATAN2PI(-D, -D)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            " -0.0  1.0 -0.0  1.0\n"
            "  1.0  0.0  1.0  0.0\n"
            " -0.0 -1.0 -0.0 -1.0\n"
            " -1.0  0.0 -1.0  0.0\n"
            "  0.0  1.0  0.0  1.0\n"
            "  1.0  0.0  1.0  0.0\n"
            "  0.0 -1.0  0.0 -1.0\n"
            " -1.0  0.0 -1.0  0.0\n"
            "  0.0  1.0  0.0  1.0\n"
            "   0.0000000000000000        1.0000000000000000        "
            "0.0000000000000000     \n"
            "                  Infinity                 -Infinity  "
            "0.50000000000000000     \n"
            "  0.25000000000000000      -0.75000000000000000     \n");
}

TEST(Intrinsic, ExtremeTexts) {
  Result r = run({"CHARACTER*2 A, B*5, C*5", "A = 'zz'", "B = 'zz'",
                  "C = MAX(A, B)", "PRINT *, C, '|', LEN(MAX(A, B))",
                  "PRINT *, MAX(B, A) .EQ. A, MIN(A, 'zz', B(1:1))", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " zz   |           5\n T z \n");
}

// A reference whose name has another type than the intrinsic (ADR-024) is
// typed by its arguments, once however deep it is.
TEST(Intrinsic, SizeAndTimeAreLinear) {
  auto expect_linear = [](auto program, int n, const char* what) {
    std::string small = program(n);
    std::string large = program(4 * n);
    EXPECT_LT(compile(large).code.size(),
              5 * compile(small).code.size() + 9) << what;
    expect_linear_time([&] { compile(small); }, [&] { compile(large); },
                       what);
  };
  expect_linear([](int n) {
    return wrapped("I = MAX(" + repeated(n, "J,") + "J)") + "      END\n";
  }, 60, "arguments");
  expect_linear([](int n) {
    return "      REAL*8 AMAX1\n" +
           wrapped("Y = " + repeated(n, "AMAX1(X,") + "X" +
                   repeated(n, ")")) + "      END\n";
  }, 100, "nested references");
  expect_linear([](int n) {
    std::string out = "      INTEGER A0(1)\n";
    for (int i = 1; i <= n; ++i)
      out += "      INTEGER A" + std::to_string(i) + "(SIZE(A" +
             std::to_string(i - 1) + "))\n";
    return out + "      PRINT *, SIZE(A" + std::to_string(n) +
           ")\n      END\n";
  }, 1000, "chain of SIZE");
}

} // namespace f77i
