#include <exception>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <interp_fixture.h>

// Array expressions (ADR-059). What programs print is in test/programs
// (array_expressions, array_assignments, array_reductions); here are the
// errors, the code, and what takes long texts.

namespace f77i {

namespace {

using interp_test::compile;
using interp_test::disassembly;
using interp_test::Result;
using interp_test::run;
using parser_test::source;

struct ErrorCase {
  std::vector<std::string> lines;   // before END
  std::string error;
};

// Errors of the parser or the compiler: nothing runs.
void expect_errors(const std::vector<ErrorCase>& cases) {
  for (const ErrorCase& c : cases) {
    std::string text;
    for (const std::string& line : c.lines)
      text += "      " + line + "\n";
    std::string error;
    try {
      compile(text + "      END\n");
    } catch (const std::exception& e) {
      error = e.what();
    }
    EXPECT_EQ(error, c.error) << c.lines.back();
  }
}

} // namespace

TEST(ArrayExpression, ShapesMustConform) {
  expect_errors({
      {{"REAL A(3), B(2)", "A = B"},
       "line 2: the shapes of 'A' and 'B' differ: 3 and 2 elements in "
       "dimension 1"},
      {{"REAL A(3), B(0:3)", "PRINT *, SQRT(A) + B"},
       "line 2: the shapes of 'A' and 'B' differ: 3 and 4 elements in "
       "dimension 1"},
      {{"REAL A(2,3), B(3,2)", "PRINT *, A*B"},
       "line 2: the shapes of 'A' and 'B' differ: 2 and 3 elements in "
       "dimension 1"},
      {{"REAL A(3), B(3,1)", "A = 2*B"},
       "line 2: the arrays 'A' and 'B' in one expression have 1 and 2 "
       "dimensions"},
      {{"LOGICAL L(3)", "REAL A(4)", "X = SUM(A, L)"},
       "line 3: the shapes of 'A' and 'L' differ: 4 and 3 elements in "
       "dimension 1"},
      // the extents that are constant are compared past one that is not
      {{"REAL A(3)", "CALL S(A, 3)", "END", "SUBROUTINE S(A, N)",
        "REAL A(N), B(3), C(4)", "A = B + C"},
       "line 6: the shapes of 'B' and 'C' differ: 3 and 4 elements in "
       "dimension 1"},
      {{"REAL A(4), B(3)", "X = DOT_PRODUCT(A, B + 1)"},
       "line 2: the shapes of 'A' and 'B' differ: 4 and 3 elements in "
       "dimension 1"},
      {{"REAL A(3), B(4)", "PRINT *, SIZE(A + B)"},
       "line 2: the shapes of 'A' and 'B' differ: 3 and 4 elements in "
       "dimension 1"},
      {{"REAL A(2,2)", "X = DOT_PRODUCT(A, A)"},
       "line 2: argument 1 of DOT_PRODUCT must be an array with one "
       "dimension"}});
}

// Bounds that are not constant are checked when the statement runs, those of
// an array between two others too.
TEST(ArrayExpression, ShapesAtRunTime) {
  Result r = run({"REAL A(4), B(4)", "DATA B /4*1.0/", "CALL S(A, B, 4)",
                  "PRINT *, A", "CALL S(A, B, 3)", "END",
                  "SUBROUTINE S(A, B, N)", "REAL A(N), B(4)", "A = B*2",
                  "END"});
  EXPECT_EQ(r.out, "   2.00000000       2.00000000       2.00000000       "
                   "2.00000000    \n");
  EXPECT_EQ(r.error, "line 9: the shapes of 'A' and 'B' differ: 3 and 4 "
                     "elements in dimension 1 (in 'S', called at line 5)");
  EXPECT_EQ(r.status, 70);

  r = run({"REAL A(2,3)", "CALL S(A, A, 2, 3)", "END",
           "SUBROUTINE S(A, B, M, N)", "REAL A(M,N), B(N,M)", "A = B",
           "END"});
  EXPECT_EQ(r.error, "line 6: the shapes of 'A' and 'B' differ: 2 and 3 "
                     "elements in dimension 1 (in 'S', called at line 2)");
  r = run({"CALL S(3)", "END", "SUBROUTINE S(N)", "REAL A(3)", "LOGICAL L(3)",
           "DATA A /3*1.0/, L /3*.TRUE./", "PRINT *, SUM(A, N), SUM(A, L)",
           "END"});
  EXPECT_EQ(r.error, "line 7: the array has no dimension 3 (in 'S', called at "
                     "line 1)");
  // MAXLOC gets the array and its mask, no loop has both
  r = run({"REAL A(4)", "LOGICAL L(3)", "CALL S(A, L, 3)", "END",
           "SUBROUTINE S(A, L, N)", "REAL A(4)", "LOGICAL L(N)",
           "PRINT *, MAXLOC(A, 1, L)", "END"});
  EXPECT_EQ(r.error, "line 8: the array and its mask have 4 and 3 elements "
                     "(in 'S', called at line 3)");
  // a dummy array that is larger than the actual argument
  r = run({"REAL A(2)", "CALL S(A)", "END", "SUBROUTINE S(A)", "REAL A(3)",
           "A = 0", "END"});
  EXPECT_NE(r.error.find("line 6: an element of the array 'A' is outside its "
                         "actual argument"), std::string::npos) << r.error;
}

TEST(ArrayExpression, WhereAScalarIsNeeded) {
  expect_errors({
      {{"REAL A(3)", "X = A"},
       "line 2: the array 'A' without subscripts where a scalar is needed"},
      {{"REAL A(3)", "X = 1 + SQRT(A)"},
       "line 2: the array 'A' without subscripts where a scalar is needed"},
      {{"LOGICAL L(3)", "IF (L) X = 1"},
       "line 2: the array 'L' without subscripts where a scalar is needed"},
      {{"INTEGER K(3)", "PRINT *, AND(K, 1)"},
       "line 2: the array 'K' without subscripts where a scalar is needed"},
      {{"REAL A(3)", "PRINT *, RANK(A + 1)"},
       "line 2: the argument of RANK must be a variable"},
      {{"INTEGER K(3)", "REAL A(3)", "A(K) = 1"},
       "line 3: an array as a subscript is not supported yet"}});
}

TEST(ArrayExpression, AssumedSizeArraysHaveNoShape) {
  for (std::string statement :
       {"A = 0", "PRINT *, A + 1", "X = SUM(A*2)", "CALL T(A*2)"}) {
    Result r = run({"REAL A(3)", "CALL S(A)", "END", "SUBROUTINE S(A)",
                    "REAL A(*)", statement, "END", "SUBROUTINE T(A)",
                    "END"});
    EXPECT_EQ(r.error, "line 6: the assumed-size array 'A' needs subscripts "
                       "here") << statement;
  }
}

TEST(ArrayExpression, ReductionErrors) {
  expect_errors({
      {{"REAL A(3)", "X = SUM(A, 2)"},
       "line 2: the array argument of SUM has no dimension 2"},
      {{"REAL A(2,3)", "PRINT *, MAXVAL(A, DIM=2)"},
       "line 2: a dimension of an array with more than one in 'MAXVAL' is "
       "not supported yet"},
      {{"REAL A(3)", "PRINT *, MAXLOC(A)"},
       "line 2: 'MAXLOC' without a dimension is not supported yet"},
      {{"REAL A(3)", "PRINT *, FINDLOC(A, 1.0, A .GT. 0)"},
       "line 2: 'FINDLOC' without a dimension is not supported yet"},
      {{"REAL A(3)", "X = SUM(A, FOO=1)"},
       "line 2: 'SUM' has no argument 'FOO'"},
      {{"REAL A(3)", "X = SUM(A, ARRAY=A)"},
       "line 2: the argument 'ARRAY' of 'SUM' is given twice"},
      {{"REAL A(3)", "X = SUM(A, DIM=1, .TRUE.)"},
       "line 2: argument without a keyword after one with a keyword in call "
       "to 'SUM'"},
      {{"REAL A(3)", "X = SUM(A, .TRUE., MASK=.TRUE.)"},
       "line 2: DIM argument of SUM must be INTEGER, not LOGICAL"},
      {{"REAL A(3)", "X = SUM(MASK=.TRUE.)"},
       "line 2: missing actual argument in call to 'SUM'"},
      {{"REAL A(3)", "X = FINDLOC(VALUE=1, DIM=1)"},
       "line 2: missing actual argument in call to 'FINDLOC'"},
      {{"REAL A(3)", "X = SUM(A, DIM=.TRUE.)"},
       "line 2: DIM argument of SUM must be INTEGER, not LOGICAL"},
      {{"REAL A(3)", "INTEGER K(3)", "X = SUM(A, K)"},
       "line 3: DIM argument of SUM must be a scalar"},
      {{"REAL A(3)", "X = SUM(A, MASK=1)"},
       "line 2: argument 3 of SUM must be LOGICAL, not INTEGER"},
      {{"REAL A(3)", "X = MAXLOC(A, 1, BACK=1)"},
       "line 2: BACK argument of MAXLOC must be LOGICAL, not INTEGER"},
      {{"INTEGER K(3)", "X = FINDLOC(K, 'A', 1)"},
       "line 2: arguments of FINDLOC are INTEGER and CHARACTER*1"},
      {{"INTEGER K(3)", "X = FINDLOC(K, K, 1)"},
       "line 2: argument 2 of FINDLOC must be a scalar"},
      {{"INTEGER K(3)", "LOGICAL L(3)", "X = DOT_PRODUCT(L, K)"},
       "line 3: arguments of DOT_PRODUCT are LOGICAL and INTEGER"},
      {{"X = SUM(AMAX1(X, Y))"}, "line 1: argument 1 of SUM must be an array"},
      {{"REAL A(3)", "PRINT *, UBOUND(A + 1, 2)"},
       "line 2: the array 'A' has no dimension 2"},
      {{"PRINT *, IS_CONTIGUOUS(X)"},
       "line 1: argument of IS_CONTIGUOUS must be an array"}});
}

// What functions with array results are to give comes later.
TEST(ArrayExpression, NoArrayResultsYet) {
  for (std::string name : {"MATMUL(A, A)", "TRANSPOSE(A)", "CSHIFT(A, 1)",
                           "SPREAD(A, 1, 2)"})
    expect_errors({{{"REAL A(2,2)", "A = " + name},
                    "line 2: the intrinsic function '" +
                        name.substr(0, name.find('(')) +
                        "' is not supported yet"}});
  // also within what cannot use one: the reference is what is not supported
  struct Within {
    std::string expression;
    std::string what;
  };
  std::string matmul = "the intrinsic function 'MATMUL'";
  for (const Within& c : std::initializer_list<Within>{
           {"SUM(MATMUL(A, A))", matmul},
           {"MATMUL(A, A)*2.0", matmul},
           {"-MATMUL(A, A)", matmul},
           {"DOT_PRODUCT(K, MATMUL(A, K))", matmul},
           {"SIZE(MATMUL(A, A))", matmul},
           {"SUM(A, MASK=MATMUL(A, A) .GT. 1.0)", matmul},
           {"MAXVAL(SHAPE(A))", "the intrinsic function 'SHAPE'"},
           {"SUM(SUM(A, 1))",
            "a dimension of an array with more than one in 'SUM'"},
           {"ANY(MAXLOC(K) .EQ. 3)", "'MAXLOC' without a dimension"},
           {"UBOUND(K + 1)", "'UBOUND' without a dimension"},
           {"SUM(TRANSFER(A, K))", "this form of 'TRANSFER'"}})
    expect_errors({{{"REAL A(2,2)", "INTEGER K(2)",
                     "PRINT *, " + c.expression},
                    "line 3: " + c.what + " is not supported yet"}});
}

TEST(ArrayExpression, Code) {
  EXPECT_EQ(disassembly({"INTEGER I(3), J(3)", "I = J", "I = 7",
                         "I = I + J", "END"}),
            "000000     2  COPY         0 1 ; I = J\n"
            "000003     3  CONST_I      7\n"
            "000005     |  STORE_4      24 ; argument\n"
            "000007     |  FILL         0 24 ; I\n"
            "000010     4  ELEMENTS     40 -> 36 ; I = I J\n"
            "000017     |  LOAD_8       64 ; elements+24\n"
            "000019     |  LOADX_I4\n"
            "000020     |  LOAD_8       80 ; elements+40\n"
            "000022     |  LOADX_I4\n"
            "000023     |  ADD_I4\n"
            "000024     |  LOAD_8       48 ; elements+8\n"
            "000026     |  STOREX_4\n"
            "000027     |  NEXT_ELEMENTS 40 48 3 -> 17\n"
            "000033     |  END_ELEMENTS 0 48 ; I\n"
            "000036     |  FREE_TEMPS\n"
            "000037     |  HALT\n");
}

// The code for one element is as long as that for a scalar.
TEST(ArrayExpression, LongExpressions) {
  constexpr int COUNT = 20000;
  std::string text = "      INTEGER I(2), J(2)\n      DATA J /1, 2/\n"
                     "      K = 1\n      I = J\n";
  for (int i = 0; i < COUNT; ++i)
    text += "     $+J+K\n";
  Result r = run(text + "      PRINT *, I\n      END\n");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "       40001       60002\n");

  auto program = [](int n) {
    std::string out = "      INTEGER A(2), B(2)\n";
    for (int i = 0; i < 40; ++i) {
      out += "      A = B";
      for (int k = 0; k < n; ++k)
        out += "\n     $+MAX(A,SUM(B*K))";
      out += "\n";
    }
    return out + "      END\n";
  };
  parser_test::expect_linear_time([&] { compile(program(10)); },
                                  [&] { compile(program(40)); },
                                  "array expressions");
}

// Lengths from the call: a copy only cuts or pads, and MAX and MIN of texts,
// for which gfortran fails, have the length of the longest.
TEST(ArrayExpression, LengthsAtRunTime) {
  Result r = run({"CHARACTER*2 C(3), E(3)*4", "DATA C /'ab', 'cd', 'ef'/",
                  "CALL S(C, E)", "PRINT '(3A)', E", "CALL S(E, C)",
                  "PRINT '(3A)', C", "END", "SUBROUTINE S(C, D)",
                  "CHARACTER*(*) C(3), D(3)", "D = C",
                  "PRINT *, LEN(MAXVAL(MAX(C, D))), LEN(MINVAL(MIN(D, C)))",
                  "PRINT *, LEN(MAXVAL(MAX(C, D)//C)), MAX(C, 'x')//'|'",
                  "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           4           4\n           6 x |x |x |\n"
                   "ab  cd  ef  \n           4           4\n"
                   "           8 x   |x   |x   |\nabcdef\n");
}

// Temporary arrays and texts are gone when a statement ends, also after many
// loops.
TEST(ArrayExpression, TemporariesEnd) {
  Result r = run({"CHARACTER*100 C(1000)", "INTEGER K(1000)",
                  "DO I = 1, 100", "C = 'a'//C(3)//'b'",
                  "K = LEN_TRIM(C//'x') + SUM(INDEX(C//'yz', 'yz'))", "ENDDO",
                  "PRINT *, K(1), K(1000)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "      101101      101101\n");
}

} // namespace f77i
