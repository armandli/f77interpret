#include <exception>
#include <initializer_list>
#include <string>

#include <gtest/gtest.h>

#include <interp_fixture.h>

// Intrinsic functions whose value is an array (ADR-060). What programs print
// is in test/programs (array_functions, matrix_products, array_dimensions);
// here are the errors, the code, and what gfortran does not give a value for.

namespace f77i {

namespace {

using interp_test::disassembly;
using interp_test::Result;
using interp_test::run;

const char* const DECLARATIONS =
    "      INTEGER M(2,3), IA(4), IB(2), M3(2,2,2)\n"
    "      REAL X(3), S\n"
    "      LOGICAL L(2,3), LV(4)\n"
    "      CHARACTER C(2)*3\n"
    "      DATA M /1, 2, 3, 4, 5, 6/, IA /3, 1, 4, 1/, IB /1, 2/\n"
    "      DATA C /'abc', 'de'/, L /6*.TRUE./, X /1.0, 2.0, 3.0/\n"
    "      K = 0\n";

} // namespace

TEST(ArrayFunction, CompileErrors) {
  struct Case {
    std::string statement;
    std::string error;
  };
  for (const Case& c : std::initializer_list<Case>{
      {"PRINT *, MATMUL(M, M)",
       "the last dimension of argument 1 of MATMUL has 3 elements, the first "
       "one of argument 2 has 2"},
      {"PRINT *, MATMUL(IA, IB)",
       "one argument of MATMUL must be an array with two dimensions"},
      {"PRINT *, MATMUL(M3, M)",
       "argument 1 of MATMUL must be an array with one or two dimensions"},
      {"PRINT *, MATMUL(L, M)",
       "arguments of MATMUL are LOGICAL and INTEGER"},
      {"PRINT *, MATMUL(C, C)",
       "argument 1 of MATMUL must be numeric or LOGICAL, not CHARACTER*3"},
      {"PRINT *, MATMUL(M, 2)", "argument 2 of MATMUL must be an array"},
      {"PRINT *, MATMUL(M)", "missing actual argument in call to 'MATMUL'"},
      {"PRINT *, MATMUL(M, M, M)", "too many arguments in call to 'MATMUL'"},
      {"PRINT *, TRANSPOSE(IA)",
       "argument 1 of TRANSPOSE must be an array with 2 dimensions"},
      {"PRINT *, TRANSPOSE(M3)",
       "argument 1 of TRANSPOSE must be an array with 2 dimensions"},
      {"PRINT *, TRANSPOSE(5)", "argument of TRANSPOSE must be an array"},
      {"PRINT *, RESHAPE(IA, 2)", "argument 2 of RESHAPE must be an array"},
      {"PRINT *, RESHAPE(IA, M)",
       "argument 2 of RESHAPE must be an array with 1 dimension"},
      {"PRINT *, RESHAPE(IA, X)",
       "argument 2 of RESHAPE must be INTEGER, not REAL"},
      {"PRINT *, RESHAPE(IA, IB, X)",
       "arguments 1 and 3 of RESHAPE are INTEGER and REAL, not of one type "
       "and kind"},
      {"PRINT *, RESHAPE(IA, IB, 1)",
       "argument 3 of RESHAPE must be an array"},
      {"PRINT *, RESHAPE(IA, IB, IA, IA)",
       "arguments 2 and 4 of RESHAPE have 2 and 4 elements"},
      {"PRINT *, RESHAPE(IA, IB, ORDER=X)",
       "argument 4 of RESHAPE must be INTEGER, not REAL"},
      {"PRINT *, SPREAD(IA, 3, 2)", "the value of SPREAD has no dimension 3"},
      {"PRINT *, SPREAD(IA, 0, 2)", "the value of SPREAD has no dimension 0"},
      {"PRINT *, SPREAD(IA, 1.0, 2)",
       "argument 2 of SPREAD must be INTEGER, not REAL"},
      {"PRINT *, SPREAD(IA, 1, IB)", "argument 3 of SPREAD must be a scalar"},
      {"PRINT *, SPREAD(IA, 1)",
       "missing actual argument in call to 'SPREAD'"},
      {"PRINT *, PACK(IA, IA)",
       "argument 2 of PACK must be LOGICAL, not INTEGER"},
      {"PRINT *, PACK(IA, L)",
       "the arrays 'IA' and 'L' in one expression have 1 and 2 dimensions"},
      {"PRINT *, PACK(IA, IB .GT. 1)",
       "the shapes of 'IA' and 'IB' differ: 4 and 2 elements in dimension 1"},
      {"PRINT *, PACK(5, .TRUE.)", "argument of PACK must be an array"},
      {"PRINT *, PACK(M, L, M)",
       "argument 3 of PACK must be an array with 1 dimension"},
      {"PRINT *, PACK(M, L, X)",
       "arguments 1 and 3 of PACK are INTEGER and REAL, not of one type and "
       "kind"},
      {"PRINT *, UNPACK(M, L, 0)",
       "argument 1 of UNPACK must be an array with 1 dimension"},
      {"PRINT *, UNPACK(IA, .TRUE., 0)",
       "argument 2 of UNPACK must be an array"},
      {"PRINT *, UNPACK(IA, L, IA)",
       "the arrays 'L' and 'IA' in one expression have 2 and 1 dimensions"},
      {"PRINT *, UNPACK(IA, L, 0.0)",
       "arguments 1 and 3 of UNPACK are INTEGER and REAL, not of one type "
       "and kind"},
      {"PRINT *, CSHIFT(5, 1)", "argument of CSHIFT must be an array"},
      {"PRINT *, CSHIFT(IA, 1.0)",
       "argument 2 of CSHIFT must be INTEGER, not REAL"},
      {"PRINT *, CSHIFT(IA, IB)", "argument 2 of CSHIFT must be a scalar"},
      {"PRINT *, CSHIFT(M, IA)",
       "dimension 1 of SHIFT of CSHIFT has 4 elements, not 3"},
      {"PRINT *, CSHIFT(M, M)",
       "argument 2 of CSHIFT must be an array with 1 dimension"},
      {"PRINT *, CSHIFT(M, 1, 3)",
       "the array argument of CSHIFT has no dimension 3"},
      {"PRINT *, CSHIFT(M, 1, IB)", "argument 3 of CSHIFT must be a scalar"},
      {"PRINT *, EOSHIFT(IA, 1, X)",
       "arguments 1 and 3 of EOSHIFT are INTEGER and REAL, not of one type "
       "and kind"},
      {"PRINT *, EOSHIFT(IA, 1, IB)",
       "argument 3 of EOSHIFT must be a scalar"},
      {"PRINT *, EOSHIFT(M, 1, IA)",
       "dimension 1 of BOUNDARY of EOSHIFT has 4 elements, not 3"},
      {"PRINT *, EOSHIFT(C, 1, 'x')",
       "arguments 1 and 3 of EOSHIFT are CHARACTER*3 and CHARACTER*1, not of "
       "one type and kind"},
      {"PRINT *, EOSHIFT(M, 1, DIM=0)",
       "the array argument of EOSHIFT has no dimension 0"},
      {"PRINT *, SHAPE(M, 3)", "invalid kind 3 for INTEGER in SHAPE"},
      {"PRINT *, SHAPE(M, KIND=IB(1))",
       "KIND argument of SHAPE must be a constant"},
      {"PRINT *, LBOUND(5)", "argument of LBOUND must be an array"},
      {"PRINT *, UBOUND(S)", "argument of UBOUND must be an array"},
      {"PRINT *, UBOUND(M, KIND=5)", "invalid kind 5 for INTEGER in UBOUND"},
      {"PRINT *, MAXLOC(5)", "argument of MAXLOC must be an array"},
      {"PRINT *, MAXLOC(L)",
       "argument of MAXLOC must be INTEGER, REAL or CHARACTER, not LOGICAL"},
      {"PRINT *, MAXLOC(M, 3)",
       "the array argument of MAXLOC has no dimension 3"},
      {"PRINT *, MAXLOC(M, 1.0)",
       "argument 2 of MAXLOC must be INTEGER or LOGICAL, not REAL"},
      {"PRINT *, MAXLOC(M, MASK=IA .GT. 1)",
       "the arrays 'M' and 'IA' in one expression have 2 and 1 dimensions"},
      {"PRINT *, MAXLOC(M, BACK=1)",
       "BACK argument of MAXLOC must be LOGICAL, not INTEGER"},
      {"PRINT *, MAXLOC(M, BACK=LV)",
       "BACK argument of MAXLOC must be a scalar"},
      {"PRINT *, FINDLOC(M, 'a')",
       "arguments of FINDLOC are INTEGER and CHARACTER*1"},
      {"PRINT *, FINDLOC(M, IB)", "argument 2 of FINDLOC must be a scalar"},
      {"PRINT *, SUM(M, 0)", "the array argument of SUM has no dimension 0"},
      {"PRINT *, SUM(M, IB)", "argument 2 of SUM must be a scalar"},
      {"PRINT *, SUM(M, 1, LV)",
       "the arrays 'M' and 'LV' in one expression have 2 and 1 dimensions"},
      {"PRINT *, SUM(L, 1)",
       "argument 1 of SUM must be numeric, not LOGICAL"},
      {"PRINT *, ALL(M, 1)",
       "argument 1 of ALL must be LOGICAL, not INTEGER"},
      {"PRINT *, NORM2(M, 1)",
       "argument 1 of NORM2 must be REAL, not INTEGER"},
      {"PRINT *, IALL(X, 1)", "argument 1 of IALL must be INTEGER, not REAL"},
      {"PRINT *, TRANSFER(IA, 1, IB)",
       "argument 3 of TRANSFER must be a scalar"},
      {"PRINT *, TRANSFER(IA, 1, 1.0)",
       "argument 3 of TRANSFER must be INTEGER, not REAL"},
      {"PRINT *, TRANSFER(IA, 1, -1)", "SIZE of TRANSFER is -1"},
      {"PRINT *, M + SUM(M, 1)",
       "the arrays 'M' and the value of SUM in one expression have 2 and 1 "
       "dimensions"},
      {"PRINT *, IA + CSHIFT(IB, 1)",
       "the shapes of 'IA' and the value of CSHIFT differ: 4 and 2 elements "
       "in dimension 1"},
      {"PRINT *, SUM(M, 1) + SUM(M, 2)",
       "the shapes of the value of SUM and the value of SUM differ: 3 and 2 "
       "elements in dimension 1"},
      {"PRINT *, IA(MAXLOC(IA))",
       "an array as a subscript is not supported yet"},
      {"PRINT *, SPREAD(RESHAPE(IA, (IB)), 4, 1)",
       "the value of SPREAD has no dimension 4"},
      {"PRINT *, MAXVAL(MAXLOC(IA), 2)",
       "the array argument of MAXVAL has no dimension 2"},
      {"PRINT *, ABS(MATMUL(M, M))",
       "the last dimension of argument 1 of MATMUL has 3 elements, the first "
       "one of argument 2 has 2"},
      {"PRINT *, S + ICHAR(C(1)(1:SHAPE(IB)))",
       "the array that 'SHAPE' gives is where a scalar is needed"},
      {"S = SHAPE(IA)",
       "the array that 'SHAPE' gives is where a scalar is needed"},
      {"IF (SUM(M, 1) .GT. 1) S = 1",
       "the array that 'SUM' gives is where a scalar is needed"},
      {"IA = SUM(M, 1)",
       "the shapes of 'IA' and the value of SUM differ: 4 and 3 elements in "
       "dimension 1"},
      {"M(1,1) = MATMUL(IB, M)",
       "the array that 'MATMUL' gives is where a scalar is needed"},
      {"WRITE (SHAPE(IA), *) 1",
       "the array that 'SHAPE' gives is where a scalar is needed"}}) {
    std::string error;
    try {
      interp_test::compile(DECLARATIONS + ("      " + c.statement) +
                           "\n      END\n");
    } catch (const std::exception& e) {
      error = e.what();
    }
    EXPECT_EQ(error, "line 8: " + c.error) << c.statement;
  }
}

// What only the run can tell. gfortran gives a value for some of them.
TEST(ArrayFunction, ErrorsAtRunTime) {
  struct Case {
    std::string before;
    std::string expression;
    std::string error;
  };
  for (const Case& c : std::initializer_list<Case>{
      {"K = 3", "SUM(M, K)", "the array argument of SUM has no dimension 3"},
      {"K = 0", "SUM(M, K)", "the array argument of SUM has no dimension 0"},
      {"K = -1", "SUM(X, K)", "the array has no dimension -1"},
      {"K = 3", "MAXLOC(M, K)",
       "the array argument of MAXLOC has no dimension 3"},
      {"K = 3", "FINDLOC(M, 1, K)",
       "the array argument of FINDLOC has no dimension 3"},
      {"K = 3", "CSHIFT(M, 1, K)",
       "the array argument of CSHIFT has no dimension 3"},
      {"K = 2", "CSHIFT(IA, 1, K)",
       "the array argument of CSHIFT has no dimension 2"},
      {"K = 0", "EOSHIFT(M, 1, DIM=K)",
       "the array argument of EOSHIFT has no dimension 0"},
      {"K = 4", "SPREAD(M, K, 2)", "the value of SPREAD has no dimension 4"},
      {"K = 0", "SPREAD(M, K, 2)", "the value of SPREAD has no dimension 0"},
      {"K = 2", "CSHIFT(M, IB, 3 - K)",
       "dimension 1 of SHIFT of CSHIFT has 2 elements, not 3"},
      {"IA(1) = 9", "RESHAPE(IB, IA)",
       "SOURCE of RESHAPE has 2 elements, 36 are needed and there is no PAD"},
      {"IB(1) = 9", "RESHAPE(IA, IB)",
       "SOURCE of RESHAPE has 4 elements, 18 are needed and there is no PAD"},
      {"IB(1) = 9", "RESHAPE(IA, IB, PACK(IA, .FALSE.))",
       "SOURCE of RESHAPE has 4 elements, 18 are needed and there is no PAD"},
      {"IB(1) = 2", "RESHAPE(IA, IB, ORDER=IB)",
       "ORDER of RESHAPE must have the numbers from 1 to 2, each of them once"},
      {"IB(1) = 0", "RESHAPE(IA, IB, ORDER=IB)",
       "ORDER of RESHAPE must have the numbers from 1 to 2, each of them once"},
      {"IB(1) = 3", "RESHAPE(IA, IB - 1, ORDER=IB)",
       "ORDER of RESHAPE must have the numbers from 1 to 2, each of them once"},
      {"IA(1) = 9", "PACK(IA, IA .GT. 0, IB)",
       "VECTOR of PACK has 2 elements, MASK selects 4"},
      {"IA(1) = 9", "UNPACK(IB, L .OR. .TRUE., M)",
       "VECTOR of UNPACK has 2 elements, MASK selects 6"},
      {"K = -2", "TRANSFER(IA, 1, K)", "SIZE of TRANSFER is -2"},
      {"K = 0", "SIZE(M, K)", "the array 'M' has no dimension 0"},
      {"K = 0", "LBOUND(M, K)", "the array 'M' has no dimension 0"},
      {"K = 0", "UBOUND(M, K)", "the array 'M' has no dimension 0"},
      {"K = 0", "SIZE(M + 1, K)", "the array 'M' has no dimension 0"},
      {"K = 3", "SIZE(TRANSPOSE(M), K)",
       "the value of TRANSPOSE has no dimension 3"},
      {"K = 3", "IA + SPREAD(1, 1, K)",
       "the shapes of 'IA' and the value of SPREAD differ: 4 and 3 elements "
       "in dimension 1"},
      {"K = 3", "MATMUL(M, SPREAD(1, 1, K + 1))",
       "the last dimension of argument 1 of MATMUL has 3 elements, the first "
       "one of argument 2 has 4"},
      {"K = 3", "MATMUL(IB, SPREAD(X, 1, K))",
       "the last dimension of argument 1 of MATMUL has 2 elements, the first "
       "one of argument 2 has 3"},
      {"K = 3", "EOSHIFT(M, SPREAD(1, 1, K + 1), 0)",
       "dimension 1 of SHIFT of EOSHIFT has 4 elements, not 3"},
      {"K = 3", "EOSHIFT(M, 1, SPREAD(0, 1, K + 1))",
       "dimension 1 of BOUNDARY of EOSHIFT has 4 elements, not 3"},
      {"K = 3", "PACK(IA, SPREAD(.TRUE., 1, K))",
       "the shapes of 'IA' and an array expression differ: 4 and 3 elements "
       "in dimension 1"},
      {"K = 3", "UNPACK(IA, L, SPREAD(IB, 2, K + 1))",
       "the shapes of an array expression and the value of SPREAD differ: 3 "
       "and 4 elements in dimension 2"},
      {"K = 3", "MAXLOC(IA, MASK=SPREAD(.TRUE., 1, K))",
       "the shapes of 'IA' and an array expression differ: 4 and 3 elements "
       "in dimension 1"}}) {
    Result r = run(DECLARATIONS + ("      " + c.before) +
                   "\n      PRINT *, " + c.expression + "\n      END\n");
    EXPECT_EQ(r.error, "line 9: " + c.error) << c.expression;
    EXPECT_EQ(r.status, 70) << c.expression;
  }
}

// Neither the extents nor the number of bytes overflow.
TEST(ArrayFunction, HugeShapes) {
  std::string large = "an array expression has more than 4294967295 bytes";
  for (const char* expression :
       {"SUM(SPREAD(M, 1, 2000000000))", "SIZE(TRANSFER(1, IA, N))",
        "SUM(SPREAD(SPREAD(M, 1, N), 1, N))", "SUM(RESHAPE(M, I8, IA))",
        "SIZEOF(SPREAD(M, 1, N))"}) {
    std::string print = std::string("PRINT *, ") + expression;
    Result r = run({"INTEGER*8 N, I8(3)", "INTEGER M(2), IA(2)",
                    "DATA M /1, 2/, IA /1, 2/",
                    "N = 4000000000_8*2000000000", "I8 = N", print, "END"});
    EXPECT_EQ(r.error, "line 6: " + large) << expression;
  }
  Result r = run({"INTEGER*8 N, I8(3)", "INTEGER M(2)", "DATA M /1, 2/",
                  "N = -9223372036854775807_8 - 1", "I8(1) = N",
                  "I8(2) = -(N + 1)", "I8(3) = I8(2)",
                  "PRINT *, SIZE(RESHAPE(M, I8)), CSHIFT(M, N)",
                  "PRINT *, EOSHIFT(M, N, 7), EOSHIFT(M, I8(2), 8)",
                  "PRINT *, SIZE(SPREAD(M, 1, N))", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           0           1           2\n"
                   "           7           7           8           8\n"
                   "           0\n");
}

// gfortran 16.2 gives places that the mask excludes: FINDLOC with DIM in three
// dimensions, and MAXLOC and MINLOC without DIM, but with BACK=.TRUE., in any
// number of them; 0 for IALL with DIM if the mask is .FALSE. or the dimension
// has no elements; and what is in memory for texts of other lengths and beyond
// SOURCE of TRANSFER.
TEST(ArrayFunction, WhereGfortranIsWrong) {
  Result r = run({"INTEGER A(1,3,2), M(2,2), IZ(0,2), IM(3)",
           "LOGICAL L(1,3,2)", "DATA IM /2, 1, 1/",
           "CHARACTER C(3)*3, D(2)*2", "DATA A /6*4/, M /1, 2, 3, 4/",
           "DATA L /2*.TRUE., .FALSE., 2*.TRUE., .FALSE./",
           "DATA C /'abc', 'def', 'ghi'/, D /'xy', 'z'/", "K = 2",
           "PRINT *, FINDLOC(A, 4, 3, L), FINDLOC(A, 4, K + 1, L)",
           "PRINT *, IALL(M, 1, .FALSE.), IALL(M, K, M .GT. 9)",
           "PRINT *, IALL(IZ, 1), MAXLOC(M, M .LT. 3, BACK=.TRUE.)",
           "PRINT *, MINLOC(IM, IM .GT. 1, BACK=.TRUE.)",
           "PRINT *, UNPACK(C, C .GT. 'b', 'x'), '|'",
           "PRINT *, RESHAPE(C, SHAPE(A(1,1,1)*M) + 1, D), '|'",
           "PRINT *, PACK(D, .FALSE., C), TRANSFER(1_1, 1)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "           1           1           0           1           1"
            "           0\n"
            "          -1          -1          -1          -1\n"
            "          -1          -1           2           1\n"
            "           1\n"
            " x  abcdef|\n"
            " abcdefghixy z  xy z  xy z  |\n"
            " abdegh           1\n");
}

// Each function reference in the arguments is evaluated once, in the order of
// the source, the inquiry functions need the shape only.
TEST(ArrayFunction, Arguments) {
  Result r = run({"INTEGER A(2), F", "EXTERNAL F", "DATA A /5, 6/",
                  "A = SPREAD(F(1), F(1), F(2)) + CSHIFT(A*F(3), F(4))",
                  "WRITE (*, *) A", "K = SIZE(CSHIFT(A, F(5))*F(6))",
                  "A = SHAPE(SPREAD(A, 1, 2)) + SUM(SPREAD(A, F(1), 2), 1)",
                  "WRITE (*, *) A", "END", "INTEGER FUNCTION F(I)",
                  "WRITE (*, *) 'F', I", "F = I", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " F           1\n F           1\n F           2\n"
                   " F           3\n F           4\n"
                   "          16          19\n F           1\n"
                   "          34          40\n");
}

TEST(ArrayFunction, Code) {
  EXPECT_EQ(disassembly({"INTEGER M(2,2), I(2)", "M = TRANSPOSE(M)",
                         "I = MATMUL(M, I) + 1", "END"}),
            "000000     2  PRODUCE      0 0 ; TRANSPOSE M - - -\n"
            "000009     |  COPY         0 1 ; M = the value of TRANSPOSE\n"
            "000012     |  FREE_TEMPS\n"
            "000013     3  PRODUCE      0 0 ; MATMUL M I - -\n"
            "000022     |  ELEMENTS     24 -> 46 ; I = the value of MATMUL\n"
            "000028     |  LOAD_8       48 ; elements+24\n"
            "000030     |  LOADX_I4\n"
            "000031     |  CONST_I      1\n"
            "000033     |  ADD_I4\n"
            "000034     |  LOAD_8       32 ; elements+8\n"
            "000036     |  STOREX_4\n"
            "000037     |  NEXT_ELEMENTS 24 32 2 -> 28\n"
            "000043     |  END_ELEMENTS 2 32 ; I\n"
            "000046     |  FREE_TEMPS\n"
            "000047     |  HALT\n");
}

// REDUCE takes a PURE function only, but the name may be that of the user's.
TEST(ArrayFunction, Reduce) {
  EXPECT_EQ(run({"INTEGER A(2)", "EXTERNAL F", "K = REDUCE(A, F)", "END"})
                .error,
            "line 3: the intrinsic function 'REDUCE' needs a PURE function, "
            "which FORTRAN 77 does not have");
  EXPECT_EQ(run({"INTEGER REDUCE", "PRINT *, REDUCE(3)", "END",
                 "INTEGER FUNCTION REDUCE(I)", "REDUCE = I + 1", "END"}).out,
            "           4\n");
}

// The names are the user's if they are declared so.
TEST(ArrayFunction, NamesOfTheUser) {
  EXPECT_EQ(run({"INTEGER PACK(2), SHAPE", "EXTERNAL SHAPE",
                 "SPREAD(I) = I*2.0", "DATA PACK /7, 8/",
                 "PRINT *, PACK(2), SHAPE(1), SPREAD(4)", "END",
                 "INTEGER FUNCTION SHAPE(I)", "SHAPE = I + 1", "END"}).out,
            "           8           2   8.00000000    \n");
}

// The time is linear in the number of references, one in another too; the
// memory of the values is free when a statement ends.
TEST(ArrayFunction, ManyReferences) {
  auto program = [](int n) {
    std::string out = "      INTEGER A(2), B(2)\n      A = B";
    for (int i = 0; i < n; ++i)
      out += "\n     $+CSHIFT(A,SUM(EOSHIFT(B,1)))";
    return out + "\n      END\n";
  };
  parser_test::expect_linear_time([&] { interp_test::compile(program(500)); },
                                  [&] { interp_test::compile(program(2000)); },
                                  "references with array values");

  constexpr int DEPTH = 200;
  std::string nested;
  for (int i = 0; i < DEPTH; ++i) nested += "\n     $CSHIFT(-";
  nested += "A";
  for (int i = 0; i < DEPTH; ++i) nested += "\n     $,1)";
  Result r = run("      INTEGER A(3)\n      DATA A /1, 2, 3/\n"
                 "      PRINT *," + nested + "\n      END\n");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           3           1           2\n");

  r = run({"INTEGER A(100000)", "A = 1", "N = 0", "DO I = 1, 100",
           "IF (ANY(CSHIFT(A, 1) .NE. 1)) STOP 1",
           "N = N + SUM(CSHIFT(A, I))", "ENDDO", "PRINT *, N", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "    10000000\n");
}

// An argument is as large as its declaration says, not as what it stands for.
TEST(ArrayFunction, ArgumentsOutsideTheirArray) {
  Result r = run({"INTEGER A(2)", "CALL S(A)", "END", "SUBROUTINE S(A)",
                  "INTEGER A(3)", "PRINT *, CSHIFT(A, 1)", "END"});
  EXPECT_NE(r.error.find("line 6: an element of the array 'A' is outside its "
                         "actual argument"), std::string::npos) << r.error;
}

} // namespace f77i
