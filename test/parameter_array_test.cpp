#include <initializer_list>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <compiler.h>
#include <interp_fixture.h>

// PARAMETER arrays and array constructors in constant expressions (ADR-064).
// What programs print is in test/programs (parameter_arrays,
// constant_constructors); here are the errors, the code, chains, and what
// gfortran 16.2 does not compute, or not right.

namespace f77i {

namespace {

using interp_test::compile;
using interp_test::disassembly;
using interp_test::Result;
using interp_test::run;

// what run gives, also for what the parser refuses
Result run_source(const std::string& text) {
  try {
    return run(text);
  } catch (const syntax_error& e) {
    return Result{.error = e.what(), .status = 1};
  }
}

Result run_lines(std::initializer_list<std::string> lines) {
  return run_source(parser_test::source(lines));
}

struct Case {
  std::string statement;
  std::string error;        // part of the message
};

// The statement is line 5.
void expect_errors(std::initializer_list<Case> cases, int status = 1) {
  const std::string declarations =
      "      INTEGER NP(3), NX(2), K\n"
      "      CHARACTER*8 FP(2), C\n"
      "      REAL XP(2), A(3)\n"
      "      PARAMETER (NP=[4,5,6], FP='(I3)', XP=1)\n";
  for (const Case& c : cases) {
    Result result =
        run_source(declarations + "      " + c.statement + "\n      END\n");
    EXPECT_EQ(result.status, status) << c.statement;
    EXPECT_NE(result.error.find("line 5: "), std::string::npos)
        << c.statement << ": " << result.error;
    EXPECT_NE(result.error.find(c.error), std::string::npos)
        << c.statement << ": " << result.error;
  }
}

} // namespace

TEST(ParameterArray, Values) {
  expect_errors({
      {"PARAMETER (NX=[1,2,3])",
       "PARAMETER 'NX' has the shape (2), its value (3)"},
      {"PARAMETER (NX=RESHAPE([1,2],[1,2]))",
       "PARAMETER 'NX' has the shape (2), its value (1,2)"},
      {"PARAMETER (NX=NP)", "PARAMETER 'NX' has the shape (2), its value (3)"},
      {"PARAMETER (NX=[1,K])", "PARAMETER 'NX': 'K' is not a constant"},
      {"PARAMETER (NX=K)", "PARAMETER 'NX': 'K' is not a constant"},
      {"PARAMETER (NX=A(1:2))", "PARAMETER 'NX': 'A' is not a constant"},
      {"PARAMETER (NX='a')",
       "PARAMETER 'NX' of type INTEGER cannot have a CHARACTER value"},
      {"PARAMETER (NX=['a','b'])",
       "PARAMETER 'NX' of type INTEGER cannot have a CHARACTER value"},
      {"PARAMETER (NX=Z'FF')", "BOZ constant Z'FF'"},
      {"PARAMETER (NX=[1,2],NX=1)", "'NX' is already a PARAMETER"},
      {"PARAMETER (NX=[1,0]/[1,0])", "division by zero"},
      {"PARAMETER (N=[1,2])", "PARAMETER 'N': an array constructor where a "
                              "scalar constant is needed"},
      {"PARAMETER (N=NP)", "PARAMETER 'N': 'NP' is an array where a scalar "
                           "constant is needed"},
      {"PARAMETER (N=NP(1:2))", "PARAMETER 'N': an array section where a "
                                "scalar constant is needed"},
      {"PARAMETER (N=NP(K))", "PARAMETER 'N': 'K' is not a constant"},
      {"PARAMETER (N=SUM([1,K]))", "PARAMETER 'N': "},
      {"PARAMETER (N=SUM([(I,I=1,K)]))", "PARAMETER 'N': "},
      {"PARAMETER (N=SUM([(NP,NP=1,3)]))",
       "implied DO variable 'NP' must be a scalar variable"},
      {"PARAMETER (N=NP(1,1))", "the array 'NP' has 1 dimensions"},
      {"INTEGER M(*)", "assumed-size array 'M' must be a dummy argument"},
  });
  EXPECT_NE(run_lines({"CHARACTER*(*) S(2)", "PARAMETER (S=['abc','de'])",
                       "END"}).error.find("line 2: PARAMETER 'S': different "
                                          "CHARACTER lengths"),
            std::string::npos);
}

TEST(ParameterArray, NeverAWrongConstant) {
  expect_errors({
      {"PARAMETER (NX=[2147483647,1]+1)", "the range of INTEGER*4"},
      {"PARAMETER (NX=2147483647+1)", "the range of INTEGER*4"},
      {"PARAMETER (NX=[3000000000_8,1_8])", "the range of INTEGER*4"},
      {"PARAMETER (NX=[1E10,1.0])", "the range of INTEGER*4"},
      {"PARAMETER (NX=3E9)", "the range of INTEGER"},
      {"PARAMETER (N=SUM([2147483647,1]))", "the range of INTEGER*4"},
      {"PARAMETER (N=SUM([(I,I=2147483646,2147483647)]))",
       "the range of INTEGER*4"},
      {"PARAMETER (N=PRODUCT([(1000,I=1,4)]))", "the range of INTEGER*4"},
      {"PARAMETER (N=SUM([(I*I,I=46340,46341)]))", "the range of INTEGER*4"},
      {"PARAMETER (N=SUM([100_1,100_1]))", "the range of INTEGER*1"},
      {"PARAMETER (R=SUM([1E38,1E38,1E38,1E38]))",
       "a constant expression has the value Infinity"},
      {"PARAMETER (R=SUM([1.0,-1.0]/0.0))", "constant"},
  });
  EXPECT_EQ(run_lines({"REAL X(2)", "PARAMETER (X=[1D300,1D0])", "END"}).error,
            "line 2: PARAMETER 'X': a constant expression has the value "
            "Infinity");
  // functions with one argument: ASan found a read of a second one
  EXPECT_EQ(run_lines({"INTEGER NX(2)", "PARAMETER (NX=[ABS(-3),ABS(-4)])",
                       "PARAMETER (N=ABS(SIZE(NX)-5))", "PRINT *, NX, N",
                       "END"}).out,
            "           3           4           3\n");
  // the last value of the loop variable is that of its kind
  EXPECT_EQ(run_lines({"PARAMETER (N=SIZE([(I,I=2147483645,2147483647)]))",
                       "PRINT *, N", "END"}).out, "           3\n");
}

TEST(ParameterArray, Limits) {
  expect_errors({
      {"PARAMETER (N=SUM([(I,I=1,65536)]))",
       "an array constructor has more than 65535 elements"},
  });
  EXPECT_EQ(run_lines({"INTEGER M(70000)", "PARAMETER (M=3)",
                       "PARAMETER (N=M(69999)+SIZE(M))", "K = 70000",
                       "PRINT *, SUM(M), M(K), N", "END"}).out,
            "      210000           3       70003\n");
  EXPECT_EQ(run_lines({"INTEGER M(70000), L(70000)", "PARAMETER (M=3)",
                       "PARAMETER (L=M*2)", "END"}).error,
            "line 3: PARAMETER 'L': an array in a constant expression has "
            "more than 65535 elements");
  EXPECT_EQ(run_lines({"INTEGER M(5000,5000)", "PARAMETER (M=3)",
                       "END"}).error,
            "line 2: PARAMETER 'M' takes more than 67108864 bytes");
  EXPECT_EQ(run_lines({"CHARACTER*50000000 C(2)", "PARAMETER (C=['a','b'])",
                       "END"}).error,
            "line 2: PARAMETER 'C' takes more than 67108864 bytes");
}

// Everything that would change a PARAMETER.
TEST(ParameterArray, NotDefined) {
  for (const std::string name : {"NP", "NP(1)", "NP(1:2)"}) {
    std::string assigned = "PARAMETER 'NP' cannot be assigned";
    std::string by_read = "PARAMETER 'NP' cannot be defined by READ";
    expect_errors({
        {name + " = 1", assigned},
        {"READ(*,*) " + name, by_read},
        {"READ(*,*) (" + name + ",I=1,2)", by_read},
    });
  }
  expect_errors({
      {"FP(1)(1:1) = 'a'", "PARAMETER 'FP' cannot be assigned"},
      {"READ(*,*) FP(1)(1:2)", "PARAMETER 'FP' cannot be defined by READ"},
      {"READ(*,*) (NP(I),I=1,3)", "PARAMETER 'NP' cannot be defined by READ"},
      {"READ(*,*,IOSTAT=NP(1)) K",
       "PARAMETER 'NP' cannot be defined by IOSTAT="},
      {"INQUIRE(5,NAME=FP(1))", "PARAMETER 'FP' cannot be defined by NAME="},
      {"WRITE(FP,*) 1", "an internal file must be"},
      {"WRITE(FP(1),*) 1", "an internal file must be"},
      {"WRITE(FP(1)(1:2),*) 1", "an internal file must be"},
      {"READ(FP(1:2),*) K", "an internal file must be"},
      {"DO 1 NP=1,3\n1     CONTINUE", "DO variable 'NP' must be a scalar"},
      {"PRINT *, (K,NP=1,2)", "variable 'NP' must be a scalar"},
      {"ASSIGN 1 TO NP(1)\n1     CONTINUE", "ASSIGN needs a scalar"},
      {"CALL SYSTEM_CLOCK(NP(1))", "argument 1 of 'SYSTEM_CLOCK' must be"},
      {"CALL RANDOM_SEED(GET=NP)", "argument 3 of 'RANDOM_SEED' must be"},
      {"CALL RANDOM_NUMBER(XP(1:2))", "argument 1 of 'RANDOM_NUMBER' must be"},
      {"CALL MVBITS(1,2,3,NP(1),2)", "argument 4 of 'MVBITS' must be"},
      {"CALL GETARG(1,FP(1)(1:2))", "argument 2 of 'GETARG' must be"},
      {"CALL ETIME(XP,T)", "argument 1 of 'ETIME' must be a variable"},
      {"T = ETIME(XP)", "argument 1 of 'ETIME' must be a variable"},
      {"T = DTIME(XP(1:2))", "argument 1 of 'DTIME' must be a variable"},
  });
}

TEST(ParameterArray, Specifications) {
  expect_errors({
      {"COMMON NP", "PARAMETER 'NP' cannot appear in COMMON"},
      {"EQUIVALENCE (NP,K)", "PARAMETER 'NP' cannot appear in EQUIVALENCE"},
      {"EQUIVALENCE (NP(1),K)", "PARAMETER 'NP' cannot appear in EQUIVALENCE"},
      {"SAVE NP", "PARAMETER 'NP' cannot be saved"},
      {"DIMENSION NP(3)", "'NP' is already dimensioned"},
      {"EXTERNAL NP", "'NP' cannot be EXTERNAL"},
      {"DATA NP/1,2,3/", "PARAMETER 'NP' cannot appear in DATA"},
      {"DATA NP(1)/1/", "PARAMETER 'NP' cannot appear in DATA"},
      {"DATA NX/NP/", "PARAMETER 'NP' in a DATA value list needs subscripts"},
      {"DATA NX/NP(1:2)/", "must be a scalar, not an array section"},
      {"DATA K/NP(4)/", "the subscript 4 of the PARAMETER 'NP' is outside 1:3"},
      {"DATA K/-NP(1)/", "sign before a PARAMETER"},
      {"DATA NX/NP(1)*7/", "expected '/', found '*'"},
      {"REAL Q(NP)", "'NP' is an array where a scalar constant is needed"},
      {"REAL Q([1,2])", "an array constructor where a scalar constant"},
      {"REAL Q(NP(K))", "non-constant bounds outside a subprogram"},
      {"REAL Q(NP(0))", "the subscript 0 of the PARAMETER 'NP' is outside"},
      {"CHARACTER*(NP) S", "CHARACTER length: 'NP' is an array where a scalar"},
      {"CHARACTER*([1]) S", "CHARACTER length: an array constructor where"},
      {"K = INT(1.0, NP)", "KIND argument of INT: 'NP' is an array where"},
      {"K = INT(1.0, NP(2))", "invalid kind 5 for INTEGER in INT"},
      // vector subscripts
      {"PARAMETER (N=SUM(NP([1,4])))",
       "subscript 4 of dimension 1 of the array 'NP' is outside its bounds"},
      {"PARAMETER (N=SUM(NP([1,K])))", "PARAMETER 'N': 'K' is not a constant"},
      {"PARAMETER (NX=A([1,2]))", "PARAMETER 'NX': 'A' is not a constant"},
      {"PARAMETER (NX=NP(FP))",
       "a subscript must be INTEGER or REAL, not CHARACTER*8"},
      {"PARAMETER (NX=NP([1]))",
       "PARAMETER 'NX' has the shape (2), its value (1)"},
      {"PARAMETER (N=NP([1]))", "where a scalar constant is needed"},
      {"NP([1,2]) = 1", "PARAMETER 'NP' cannot be assigned"},
      {"READ (*,*) NP([1,2])", "PARAMETER 'NP' cannot be defined by READ"},
  });
  expect_errors({
      {"PRINT *, NP(4)", "subscript 4 of dimension 1 of the array 'NP' is "
                         "outside its bounds 1:3"},
      {"PRINT *, NP(K+7)", "is outside its bounds 1:3"},
  }, 70);
}

// gfortran puts 7 and 8 into other elements, or does not take SUM.
TEST(ParameterArray, SubscriptsInData) {
  EXPECT_EQ(run_lines({"INTEGER NP(2), K(4)", "PARAMETER (NP=[4,2])",
                       "DATA (K(NP(I)),I=1,2)/7,8/, K(1), K(3)/1,3/",
                       "PRINT '(4I2)', K", "END"}).out, " 1 8 3 7\n");
  EXPECT_EQ(run_lines({"INTEGER K(6)",
                       "DATA (K(SUM([(J,J=1,I)])),I=1,3)/7,8,9/",
                       "PRINT '(6I2)', K", "END"}).out, " 7 0 8 0 0 9\n");
  EXPECT_NE(run_lines({"INTEGER K(6)",
                       "DATA (K(SUM([(I,I=1,2)])),I=1,1)/7/",
                       "PRINT *, K", "END"}).error.find("the variable 'I' of an implied DO"),
            std::string::npos);
}

// A procedure gets a copy, and cannot change what a later statement reads.
TEST(ParameterArray, Arguments) {
  EXPECT_EQ(run_lines({"INTEGER NP(3)", "PARAMETER (NP=[4,5,6])", "K = 3",
                       "CALL S(NP, 3)", "CALL S((NP), 3)",
                       "CALL S(NP(1:3), 3)", "CALL S(NP(3:1:-1), 3)",
                       "CALL S(NP(2), 1)", "CALL S(NP(K), 1)",
                       "PRINT '(5I3)', NP, NP(K), NP(1)", "END",
                       "SUBROUTINE S(J, N)", "INTEGER J(N)",
                       "PRINT '(3I3)', J", "J(1) = 0", "J(N) = 0",
                       "END"}).out,
            "  4  5  6\n  4  5  6\n  4  5  6\n  6  5  4\n  5\n  6\n"
            "  4  5  6  6  4\n");
}

// The elements are in no storage, and an element with constant subscripts is
// a constant.
TEST(ParameterArray, Code) {
  Chunk chunk = compile(parser_test::source(
      {"INTEGER NP(1000)", "PARAMETER (NP=[(I,I=1,1000)])",
       "PRINT *, NP(7)", "END"}));
  EXPECT_EQ(chunk.arrays.size(), 0u);
  EXPECT_EQ(disassembly({"INTEGER NP(3)", "PARAMETER (NP=[4,5,6])",
                         "K = NP(2)", "END"}),
            disassembly({"INTEGER NQ(3)", "PARAMETER (N=5)",
                         "K = N", "END"}));
  chunk = compile(parser_test::source(
      {"INTEGER NP(1000)", "PARAMETER (NP=[(I,I=1,1000)])",
       "K = NP(K)+NP(K+1)+SUM(NP)", "PRINT *, NP", "END"}));
  EXPECT_EQ(chunk.arrays.size(), 1u);
  EXPECT_LT(chunk.storage_size, 100u);
}

// Each PARAMETER is computed once: 8000 of them take less than a second.
TEST(ParameterArray, Chains) {
  std::string arrays = "      INTEGER P0(3)\n      PARAMETER (P0=[1,2,3])\n";
  std::string bounds = arrays;
  std::string back;
  for (int i = 1; i < 8000; ++i) {
    std::string name = "P" + std::to_string(i);
    std::string last = "P" + std::to_string(i - 1);
    arrays += "      INTEGER " + name + "(3)\n      PARAMETER (" + name +
              "=" + last + "+1)\n";
    bounds += "      INTEGER " + name + "(" + last + "(3))\n      PARAMETER (" +
              name + "=[" + last + "(3:2:-1), " + last + "(3)])\n";
    back += "      INTEGER " + last + "(3)\n      PARAMETER (" + last + "=" +
            name + "+1)\n";
  }
  Result r = run_source(arrays + "      PRINT *, P7999\n      END\n");
  EXPECT_EQ(r.out, "        8000        8001        8002\n") << r.error;
  r = run_source(bounds + "      PRINT *, P7999\n      END\n");
  EXPECT_EQ(r.out, "           3           2           3\n") << r.error;
  EXPECT_EQ(run_source(back + "      END\n").error,
            "line 2: PARAMETER 'P0': 'P1' is not a constant");
}

} // namespace f77i
