#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <random>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <array_layout.h>
#include <interp_fixture.h>

// Vector subscripts (ADR-065). What programs print is in test/programs
// (vector_subscripts, vector_targets); here are the errors, the code, random
// assignments, and what gfortran does not give a value for.

namespace f77i {

namespace {

using interp_test::disassembly;
using interp_test::Result;
using interp_test::run;

const char* const DECLARATIONS =
    "      INTEGER A(5), IS(2), BAD(2), M(3,4), Q(4), R(4,2), K\n"
    "      LOGICAL L(2)\n"
    "      CHARACTER*4 C(3), CI*9\n"
    "      DATA A /10,20,30,40,50/, IS /2,3/, BAD /1,9/, M /12*7/, K /2/\n";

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
void expect_errors(std::initializer_list<Case> cases, int status) {
  for (const Case& c : cases) {
    Result result = run_source(DECLARATIONS + ("      " + c.statement) +
                               "\n      END\n");
    EXPECT_EQ(result.status, status) << c.statement;
    EXPECT_NE(result.error.find("line 5: "), std::string::npos)
        << c.statement << ": " << result.error;
    EXPECT_NE(result.error.find(c.error), std::string::npos)
        << c.statement << ": " << result.error;
  }
}

std::string output(std::initializer_list<std::string> statements) {
  std::string text = DECLARATIONS;
  for (const std::string& statement : statements)
    text += "      " + statement + "\n";
  Result result = run_source(text + "      END\n");
  EXPECT_EQ(result.error, "");
  return result.out;
}

bool has(const std::string& text, const std::string& name) {
  return text.find("  " + name) != std::string::npos;
}

} // namespace

TEST(VectorSubscript, CompileErrors) {
  const char* const rank = "a subscript must be a scalar or an array with one "
                           "dimension, not 2";
  const char* const twice = "has the value 1 twice, but its elements are "
                            "changed";
  const char* const file = "an internal file must not have an array as a "
                           "subscript";
  expect_errors({
      {"PRINT *, A(L)", "a subscript must be INTEGER or REAL, not LOGICAL"},
      {"A(C) = 1", "a subscript must be INTEGER or REAL, not CHARACTER*4"},
      {"PRINT *, SIZE(A(L))", "must be INTEGER or REAL, not LOGICAL"},
      {"PRINT *, A(M)", rank},
      {"A(M(1:2,3:4)) = 0", rank},
      {"PRINT *, SIZEOF(A(TRANSPOSE(M)))", rank},
      {"PRINT *, A(MATMUL(M, TRANSPOSE(M)))", rank},
      {"PRINT *, M(IS)", "the array 'M' has 2 dimensions"},
      {"PRINT *, A(IS,1)", "the array 'A' has 1 dimensions"},
      {"PRINT *, A(IS:3)",
       "the array 'IS' without subscripts where a scalar is needed"},
      {"PRINT *, A(1:3:IS([1]))",
       "a section of 'IS' where a scalar is needed"},
      {"A(IS) = [1,2,3]",
       "the shapes of a section of 'A' and an array constructor differ: 2 and "
       "3 elements in dimension 1"},
      {"A(IS) = A", "2 and 5 elements in dimension 1"},
      {"PRINT *, M(IS,:) + M(:,IS)", "2 and 3 elements in dimension 1"},
      {"A(IS) = 'x'", "cannot convert CHARACTER*1 to INTEGER"},
      // where a scalar is needed
      {"K = A(IS)", "a section of 'A' where a scalar is needed"},
      {"IF (L([1])) K = 1", "a section of 'L' where a scalar is needed"},
      {"WRITE (*, *, IOSTAT=IS([1])) K",
       "a section of 'IS' where a scalar is needed"},
      {"INQUIRE (10, OPENED=L([1]))",
       "a section of 'L' where a scalar is needed"},
      {"WRITE (*, IS([1,2])) K",
       "a format that is an array section must be CHARACTER, not INTEGER"},
      // an element cannot get two values
      {"A([1,1]) = 0", twice},
      {"M([1,2],[1,1]) = M(1:2,1:2)", twice},
      {"C([1,1])(2:3) = 'x'", twice},
      {"READ (*, *) A([1,1])", twice},
      {"A([(1,I=1,2)]) = 5", twice},
      {"A([1,2]*0+1) = 5", twice},
      {"A(ABS([-1,1])) = [3,4]", twice},
      {"A([1.5,1.2]) = [3,4]", twice},
      {"A(RESHAPE([1,1],[2])) = 0", twice},
      {"M([IS(1),[1,1]],:) = 0", twice},
      {"READ (*, *) M(:,[(1,I=1,2)])", twice},
      {"WRITE (C(IS), '(A)') 'x'", file},
      {"READ (C([1,2]), *) K", file},
      {"EQUIVALENCE (Q([1,2]), J)", "EQUIVALENCE subscript"},
      {"DATA Q(IS) /1,2/", "DATA subscript: 'IS' is not a constant"},
      {"DATA Q([1,5]) /1,2/", "DATA element of 'Q' above the array upper"},
      {"DATA Q([0,1]) /1,2/", "DATA element of 'Q' below the array lower"},
      {"DATA Q([.TRUE.]) /1/", "a DATA subscript must be INTEGER"},
      {"DATA Q(RESHAPE([1,2],[2,1])) /1,2/", "not 2"},
      {"DATA Q([1,3]) /1/", "more variables than values"},
      {"DATA Q([1,3]) /3*1/", "more values than variables"},
      {"DATA (Q([I,I+2]), I=1,2) /4*1/", "'I' is not a constant"},
  }, 1);
}

TEST(VectorSubscript, ErrorsAtRunTime) {
  const char* const nine = "subscript 9 of dimension 1 of the array 'A' is "
                           "outside its bounds 1:5";
  expect_errors({
      {"PRINT *, A(BAD)", nine},
      {"PRINT *, SUM(A(BAD))", nine},
      {"A(BAD) = 0", nine},
      {"A(IS) = A(BAD)", nine},
      {"A(BAD) = A(IS)", nine},
      {"READ (*, *) A(BAD)", nine},
      {"PRINT *, M(IS,BAD)",
       "subscript 9 of dimension 2 of the array 'M' is outside its bounds "
       "1:4"},
      {"PRINT *, A(BAD*9223372036854775807_8)",
       "subscript 9223372036854775807 of dimension 1"},
      {"PRINT *, A(BAD*1E30)", "subscript 9223372036854775807 of dimension"},
      {"A(PACK(IS,L.OR..TRUE.)) = [(I,I=1,K+1)]",
       "2 and 3 elements in dimension 1"},
      {"PRINT *, C(IS)(K:K+3)",
       "the substring (2:5) of 'C' is outside its 4 characters"},
  }, 70);
  // nothing is stored unless all subscripts are right
  Result r = run_lines({"INTEGER A(3), B(3)", "COMMON A", "B = [1,2,4]",
                        "A = 0", "CALL S", "A(B) = 5", "END",
                        "SUBROUTINE S", "END"});
  EXPECT_EQ(r.error, "line 6: subscript 4 of dimension 1 of the array 'A' is "
                     "outside its bounds 1:3");
}

// Without elements the subscripts are checked from the last dimension on to
// one that is empty, as gfortran does.
TEST(VectorSubscript, ErrorsWithoutElements) {
  const std::string declarations =
      "      INTEGER T(3,3,3), IZ(2), IG(2)\n      T = 1\n"
      "      IZ = [1,99]\n      IG = [1,2]\n";
  auto error = [&](const std::string& statement) {
    return run(declarations + "      " + statement + "\n      END\n",
               "1\n").error;
  };
  const Case cases[] = {
      {"(IG(1:0),IG,IZ)", "3"}, {"(2:1,IG,IZ)", "3"}, {"(2:1,IZ,IG)", "2"},
      {"(IG,2:1,IZ)", "3"}, {"(2:1,IZ,2)", "2"}, {"(2:1,2,IZ)", "3"},
      {"(IZ,2:1,IG)", ""}, {"(IZ,IZ,2:1)", ""}, {"(2:1,IZ,2:1)", ""},
      {"(IZ,2:1,2)", ""}};
  for (const Case& c : cases) {
    std::string expected = c.error.empty() ? "" :
        "line 5: subscript 99 of dimension " + c.error + " of the array 'T' "
        "is outside its bounds 1:3";
    std::string section = "T" + c.statement;
    for (const std::string& statement :
         {section + " = 5", "PRINT *, SUM(" + section + ")",
          "PRINT *, " + section, "READ (*,*) " + section,
          section + " = " + section + " + 1"})
      EXPECT_EQ(error(statement), expected) << statement;
  }
  // an assumed size has a lower bound only
  auto dummy = [](const std::string& last) {
    return run_lines({"INTEGER M(3,4)", "CALL S(M)", "END", "SUBROUTINE S(T)",
                      "INTEGER T(3,*), J(2)", "J = [1," + last + "]",
                      "T(2:1,J) = 5", "END"}).error;
  };
  EXPECT_EQ(dummy("99"), "");
  EXPECT_NE(dummy("0").find("subscript 0 of dimension 2"), std::string::npos);
}

// The dummy may be larger than its actual argument.
TEST(VectorSubscript, AssumedSize) {
  for (const char* use : {"PRINT *, A(J)", "A(J) = 0", "READ (*,*) A(J)"}) {
    Result r = run_lines({"INTEGER B(3)", "B = 1", "CALL S(B)", "END",
                          "SUBROUTINE S(A)", "INTEGER A(*), J(2)",
                          "J = [4,1]", use, "END"});
    EXPECT_NE(r.error.find("line 8: an element of the array 'A' is outside "
                           "its actual argument of 12 bytes"),
              std::string::npos) << use << ": " << r.error;
  }
  Result r = run_lines({"INTEGER B(3)", "CALL S(B)", "END", "SUBROUTINE S(A)",
                        "INTEGER A(0:*), J(2)", "J = [0,-1]", "A(J) = 0",
                        "END"});
  EXPECT_NE(r.error.find("subscript -1 of dimension 1 of the array 'A' is "
                         "outside its bounds 0:*"), std::string::npos)
      << r.error;
}

// After an error the elements read so far have their values and the others
// keep theirs; gfortran 16.2 stores garbage in those.
TEST(VectorSubscript, ReadThatFails) {
  EXPECT_EQ(output({"CI = '7 8 x'", "READ (CI, *, IOSTAT=K) A([4,2,1])",
                    "PRINT '(6I4)', A, K/K"}),
            "  10   8  30   7  50   1\n");
}

// The size of a section does not depend on whether its subscripts are right.
// gfortran -fcheck=bounds checks them, but only if it computes them.
TEST(VectorSubscript, InquiriesDoNotCheck) {
  EXPECT_EQ(output({"PRINT '(3I4)', SIZE(A(BAD)), SHAPE(M(BAD,IS))"}),
            "   2   2   2\n");
}

// gfortran refuses the first assignment, too, as it sees that both are the
// same expression, but not the one with a PARAMETER array alone.
TEST(VectorSubscript, LastValueStays) {
  EXPECT_EQ(output({"INTEGER NP(2)", "PARAMETER (NP=[1,1])",
                    "A([IS(1),IS(1)]) = [1,2]", "A([K+1,3]) = [3,4]",
                    "A(NP) = [5,6]", "PRINT '(5I4)', A"}),
            "   6   2   4  40  50\n");
}

// The value and the subscripts are read before anything is stored; gfortran
// 16.2 makes no copy of the target here.
TEST(VectorSubscript, TargetIsItsOwnSubscript) {
  EXPECT_EQ(output({"INTEGER J(6)", "J = [3,1,2,6,5,4]", "J(J) = J(J) + 1",
                    "PRINT '(6I2)', J", "J(:5) = [2,3,1,5,4]",
                    "CI = '4 5 1 2 3'", "READ (CI,*) J(J(:5))",
                    "PRINT '(5I2)', J(:5)", "A([K,K,3]) = A([K,K,3]) + 1",
                    "PRINT '(5I3)', A", "CI = '1,,3'", "READ (CI,*) A([3,1,2])",
                    "PRINT '(5I3)', A"}),
            " 4 2 3 7 6 5\n 1 4 5 3 2\n 10 21 31 40 50\n 10  3  1 40 50\n");
}

// gfortran 16.2 stores all values for a PARAMETER array as a subscript in the
// first element, and rejects the second statement.
TEST(VectorSubscript, DataWhereGfortranIsWrong) {
  EXPECT_EQ(output({"PARAMETER (NP1=1)", "INTEGER NP(2)",
                    "PARAMETER (NP=[3,1])", "DATA Q(NP) /1,2/",
                    "DATA (R(NP+1,3-I), I=1,2) /1,2,3,4/", "PRINT '(4I2)', Q",
                    "PRINT '(4I2)', R"}),
            " 2 0 1 0\n 0 4 0 3\n 0 2 0 1\n");
}

// Not copied back, unlike in gfortran 16.2, which does so for substrings.
TEST(VectorSubscript, SubstringsAsArguments) {
  Result r = run_lines({"CHARACTER*3 C(2)", "INTEGER J(2)", "C = 'abc'",
                        "J = [2,1]", "CALL S(C(J)(2:3))", "PRINT *, C", "END",
                        "SUBROUTINE S(T)", "CHARACTER*2 T(2)", "T = 'x'",
                        "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " abcabc\n");
}

// gfortran 16.2 takes characters for the subscripts of the target.
TEST(VectorSubscript, ConcatenationInTarget) {
  EXPECT_EQ(output({"C = ['ab  ','cd  ','ef  ']",
                    "C(IS) = C(IS([2,1]))(1:2)//C([1,1])(1:2)",
                    "PRINT *, C"}),
            " ab  efabcdab\n");
}

TEST(VectorSubscript, Code) {
  EXPECT_EQ(disassembly({"INTEGER A(9), B(3)", "COMMON A, B", "A(B) = 0",
                         "END"}).find("SECTION "), std::string::npos);
  auto code = [](const std::string& statement) {
    return disassembly({"INTEGER A(9), B(3), M(3,4)", "COMMON A, B, M",
                        statement, "END", "SUBROUTINE S(X)", "END"});
  };
  std::string text = code("M(2:3,B) = 0");
  EXPECT_TRUE(has(text, "SECTION "));
  EXPECT_TRUE(has(text, "SECTION_LIST "));
  EXPECT_FALSE(has(text, "GATHER "));
  text = code("PRINT *, A(B)");
  EXPECT_TRUE(has(text, "SECTION_LIST "));
  EXPECT_TRUE(has(text, "GATHER "));
  // a scalar subscript with an array in it is none
  text = code("PRINT *, A(MAXVAL(B)), A(MAXLOC(B,1))");
  EXPECT_FALSE(has(text, "SECTION_LIST "));
  // a copy
  text = code("CALL S(A(B))");
  EXPECT_TRUE(has(text, "GATHER "));
  EXPECT_FALSE(has(text, "SCATTER "));
  // constants, for which the subscripts are not even computed
  text = code("PRINT *, SIZE(M(B,:)), IS_CONTIGUOUS(A(B))");
  EXPECT_FALSE(has(text, "SECTION_LIST "));
}

// The arrays in scalar subscripts keep the numbers that they had before there
// were vector subscripts: programs without these keep their code.
TEST(VectorSubscript, NumbersOfOtherArrays) {
  auto code = [](const std::string& statement) {
    return disassembly({"INTEGER IB(3), NP(3)", "PARAMETER (NP=[3,1,2])",
                        "REAL A(3), B(3)", "COMMON IB, A, B", statement,
                        "END"});
  };
  std::string text = code("A = A + A(MAXLOC(NP,1)) + CSHIFT(A,1)");
  EXPECT_NE(text.find("ARRAY_DATA   1 ; NP\n"), std::string::npos) << text;
  for (const char* shape : {"[3]", "SHAPE(IB)", "NP(1:1)", "[(3,I=1,1)]",
                            "MAXLOC([1,1,2])", "SPREAD(3,1,1)"}) {
    text = code("A(MAXLOC(RESHAPE(IB," + std::string(shape) +
                "),1)) = SUM(CSHIFT(B,1))");
    EXPECT_NE(text.find("ARRAY_DATA   1 ; the value of CSHIFT\n"),
              std::string::npos) << text;
  }
}

TEST(VectorSubscript, LargeSections) {
  const std::string declarations =
      "      INTEGER A(1,1,1,1,1,1,1), I(1000)\n      I = 1\n";
  Result r = run_source(declarations + "      A(I,I,1,1,1,1,1) = 5\n"
                        "      PRINT *, A, SIZE(A(I,I,I,1,1,1,1))\n"
                        "      A(I,I,I,I,I,I,I) = 6\n      END\n");
  EXPECT_EQ(r.out, "           5  1000000000\n");
  EXPECT_EQ(r.error, "line 5: a section of the array 'A' has too many "
                     "elements");
}

TEST(VectorSubscript, Nested) {
  std::string text = "      INTEGER A(3), B(3)\n"
                     "      DATA A /2,3,1/, B /3,1,2/\n      PRINT *, ";
  for (int i = 0; i < 300; ++i) text += "\n     & A(";
  text += "B";
  for (int i = 0; i < 300; ++i) text += "\n     & )";
  Result r = run_source(text + "\n      END\n");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           3           1           2\n");
}

// J = A(MAXLOC(RESHAPE(B, shape), 1)), which has no vector subscript: the
// compiler asks for the rank and the number of elements of shape.
void expect_shape(const std::string& shape) {
  std::string text = "      INTEGER A(3), B(3)\n"
                     "      DATA A /2,3,1/, B /3,1,2/\n"
                     "      J = A(MAXLOC(RESHAPE(B," + shape + "),1))\n"
                     "      PRINT *, J\n      END\n";
  Result r;
  double time = parser_test::cpu_seconds([&] { r = run_source(text); }, 1);
  EXPECT_EQ(r.error, "") << shape.substr(0, 60);
  EXPECT_EQ(r.out, "           2\n") << shape.substr(0, 60);
  EXPECT_LT(time, 10) << shape.substr(0, 60);
}

// It asks once for each function, or the time would double with every level.
TEST(VectorSubscript, NestedShapes) {
  struct Form {
    std::string open;
    std::string inner;
    std::string close;
  };
  for (const Form& form : {Form{"SHAPE(RESHAPE(B,", "[3]", "))"},
                           Form{"1+0*MAXLOC(RESHAPE(B,", "[3]", "))"},
                           Form{"SHAPE(CSHIFT(RESHAPE(B,", "[3]", "),1))"},
                           Form{"[3]+0*SHAPE(SPREAD(1,1,SUM(", "[3]", ")))"}}) {
    std::string shape;
    for (int i = 0; i < 100; ++i) shape += "\n     & " + form.open;
    shape += form.inner;
    for (int i = 0; i < 100; ++i) shape += "\n     & " + form.close;
    expect_shape(shape);
  }
}

// It finds the first array in one walk, not one for each operator.
TEST(VectorSubscript, ChainedShapes) {
  for (const char* term : {"+0", "+0*[1]", "+0*RESHAPE([1],[1])"}) {
    std::string shape = "[3]";
    for (int i = 0; i < 10000; ++i) shape += "\n     & " + std::string(term);
    expect_shape(shape);
  }
  std::string shape = "3";
  for (int i = 0; i < 10000; ++i) shape += "\n     & +0";
  expect_shape(shape + "+[0]");
}

// Whether a value comes twice is not looked for in constants that take long.
TEST(VectorSubscript, TargetWithManyTrips) {
  std::string index = "1";
  for (int i = 0; i < 40; ++i)
    index = "\n     & MAXVAL([(" + index + "\n     & ,I=1,3)])";
  std::string text = "      INTEGER A(3)\n      IF (.FALSE.) A([" + index +
                     "]) = 0\n      PRINT *, 'done'\n      END\n";
  Result r;
  double time = parser_test::cpu_seconds([&] { r = run_source(text); }, 1);
  EXPECT_LT(time, 10);
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " done\n");
}

// The loops in the constant subscripts of a statement may have 65536 trips
// together, for this check.
namespace {

// a loop that adds nothing, count trips long, in a constant of the value 1
std::string slow_one(const std::string& count) {
  return "\n     & 1+SUM([((0,K=1,0),J=1," + count + ")])\n     & ";
}

void expect_checked(const std::string& target, bool checked) {
  std::string text = "      INTEGER A(9), IS(2), M(9,9), NP(300,200)\n"
                     "      CHARACTER*10000000 CB\n"
                     "      PARAMETER (NP=1, CB='A')\n      IS = 3\n"
                     "      IF (.FALSE.) " + target + " = 0\n"
                     "      PRINT *, 'done'\n      END\n";
  Result r;
  double time = parser_test::cpu_seconds([&] { r = run_source(text); }, 1);
  EXPECT_LT(time, 10) << target;
  bool found = r.error.find("has the value 1 twice, but its elements are "
                            "changed") != std::string::npos;
  EXPECT_EQ(found, checked) << target << r.error;
  if (not checked) EXPECT_EQ(r.out, " done\n") << target << r.error;
}

} // namespace

TEST(VectorSubscript, TargetTripsAreCounted) {
  const std::string few = slow_one("60000");
  expect_checked("A([" + few + ",1])", true);
  expect_checked("A([" + slow_one("70000") + ",1])", false);
  expect_checked("A([" + slow_one("2000000000") + ",1])", false);
  // bounds with functions and variables of other loops
  expect_checked("A([(1,I=1,MAX(1,2))])", true);
  expect_checked("A([(1,I=1,SIZE([1,2]))])", true);
  expect_checked("A([((1,J=1,I),I=1,2)])", true);
  expect_checked("A([" + slow_one("MAX(1,60000)") + ",1])", true);
  expect_checked("A([" + slow_one("MAX(1,2000000000)") + ",1])", false);
  expect_checked("A([1+SUM([(((0,K=1,0),J=1,I*2000000000)\n     & ,I=1,1)])"
                 ",1])", false);
  expect_checked("A([1+SUM([(((0,K=1,0),J=1,2000000000)\n     & ,I=1,"
                 "MAX(1,2))]),1])", false);
  // those of a shape are found by a VM of their own
  expect_checked("A(RESHAPE([1,1],[1" + slow_one("2000000000") +
                 "]))", false);
}

// The parts of a constructor that are constant, next to others.
TEST(VectorSubscript, TargetTripsOfConstantItems) {
  const std::string few = slow_one("MAX(1,60000)");
  const std::string many = slow_one("MAX(1,2000000000)");
  expect_checked("A([IS(1),1,1])", true);
  expect_checked("A([IS(1),1,[1]])", true);
  expect_checked("A([IS(1),[" + few + ",1]])", true);
  expect_checked("A([IS(1),[" + many + ",1]])", false);
  // no scalar with an array in it is computed here
  expect_checked("A([IS(1)," + many + ",1])", false);
}

// The items, the dimensions and the elements of an input list share them.
TEST(VectorSubscript, TargetTripsOfAStatement) {
  const std::string half = slow_one("40000");
  expect_checked("A([IS(1),[" + half + "],[1]])", true);
  expect_checked("A([IS(1),[" + half + "],[" + half + "]])", false);
  expect_checked("M([" + half + "],[1,1])", true);
  expect_checked("M([" + half + "],[" + half + ",1])", false);
  // what needs none is checked in any case
  expect_checked("M([" + slow_one("2000000000") + "],[1,1])", true);
  auto read = [](const std::string& last) {
    return run_source("      INTEGER A(9)\n      READ (*,*,END=9) A([" +
                      slow_one("40000") + "]),\n     & A([" + last +
                      ",1])\n    9 PRINT *, 'end'\n      END\n");
  };
  EXPECT_EQ(read(slow_one("40000")).out, " end\n");
  EXPECT_NE(read(slow_one("20000")).error, "");
  EXPECT_NE(read("1").error, "");
  // the next statement has as many again
  std::string next = "      INTEGER A(9)\n      A([" + slow_one("40000") +
                     "]) = 0\n      A([" + slow_one("40000") +
                     ",1]) = 0\n      END\n";
  EXPECT_NE(run_source(next).error.find("twice"), std::string::npos);
}

// What one trip does with whole arrays and texts counts, too.
TEST(VectorSubscript, TargetTripsWithArrays) {
  expect_checked("A([(SUM(NP)/60000,J=1,3)])", true);
  expect_checked("A([(SUM(NP)/60000,J=1,60000)])", false);
  expect_checked("A([(SUM(NP*0+J*0)+1,J=1,60000)])", false);
  expect_checked("A([(SUM(MATMUL(NP,RESHAPE(NP,[200,300])))\n     & *0+1,"
                 "J=1,60000)])", false);
  expect_checked("A([(SIZE(SPREAD([1],1,J*0+60000))*0+1\n     & ,"
                 "J=1,60000)])", false);
  expect_checked("A([(SUM(NP(NP(1:200,1),J*0+1))*0+1\n     & ,"
                 "J=1,60000)])", false);
  expect_checked("A([(ICHAR(REPEAT('A',J*0+10000000))*0+1\n     & ,"
                 "J=1,60000)])", false);
}

// Padding, comparing and making long texts, and orders of Bessel functions: in
// loops whose bounds have a function, and cheap forms of the same.
TEST(VectorSubscript, TargetTripsWithWorkInOneInstruction) {
  auto ones = [](const std::string& value, const std::string& trips) {
    return "A([(1+0*\n     & " + value + "\n     & ,J=1," + trips + ")])";
  };
  auto padded = [](const std::string& length, const std::string& item) {
    return "SIZE([CHARACTER(" + length + ")::\n     & (" + item +
           ",K=1,MAX(1,MOD(J,2)))])";
  };
  for (const char* item : {"'A'", "['A']", "['A','B']"}) {
    expect_checked(ones(padded("100000000", item), "20000"), false);
    expect_checked(ones(padded("100", item), "200"), true);
  }
  // the first item gives the length
  expect_checked(ones("SIZE([('A'//CHAR(64+J),K=1,2)])", "200"), true);
  for (const char* function : {"LGE", "LGT", "LLE", "LLT"})
    for (bool first : {false, true}) {
      std::string arguments = first ? "(CB,CHAR(64+J))" : "(CHAR(64+J),CB)";
      expect_checked(ones("MERGE(1,0," + (function + arguments) + ")",
                          "60000"), false);
      arguments = first ? "('AB',CHAR(64+J))" : "(CHAR(64+J),'AB')";
      expect_checked(ones("MERGE(1,0," + (function + arguments) + ")",
                          "100"), true);
    }
  for (const char* value :
       {"ICHAR(MAX(CHAR(64+J),CB))", "ICHAR(MIN(CB,CHAR(64+J)))",
        "SCAN(CB,CB(1:J-J))", "INDEX(CB,CB(1:J-J+9)//'B')",
        "ICHAR(REPEAT('A',10000000+J))",
        "ICHAR(MAXVAL([CHARACTER(10000000)::('A',K=1,J-J)]))",
        "ICHAR(TRANSFER(J,CB))", "INT(BESSEL_JN(100000000,2D8+J))",
        "INT(BESSEL_YN(-100000000,2D8+J))",
        "INT(BESSEL_JN(-2147483647-1,2D8+J))"})
    expect_checked(ones(value, "60000"), false);
  for (const char* value :
       {"INT(BESSEL_JN(3,1D0+J))", "INT(BESSEL_JN(-3,1D0+J))",
        "ICHAR(CB(J:))", "LEN(CB(J:))", "ICHAR(REPEAT('A',J))",
        "MAXLOC(['A','C',CHAR(64+J)],1)", "MAX(J,1)",
        "ICHAR(MAXVAL(['A',CHAR(64+J)]))"})
    expect_checked(ones(value, "100"), true);
}

// MOD, MODULO and the functions that reduce an angle in degrees or half turns
// first take a step for each bit that the exponents of the operands differ by.
TEST(VectorSubscript, TargetTripsWithModulo) {
  // the loop and its values take 60000 of the 65536 trips
  auto checked = [](const std::string& value, bool expected) {
    expect_checked("A([(1+0*MERGE(1,2,\n     & " + value +
                   "\n     & .GT.0),J=1,30000)])", expected);
  };
  for (const char* function : {"MOD", "MODULO"}) {
    auto with = [&](const char* arguments) {
      return function + ("(" + (arguments + std::string(")")));
    };
    for (const char* arguments :
         {"1D308,3D-308*J", "-1D308,3D-308*J", "1D308,-3D-308*J",
          "-1D308,-3D-308*J", "1D308,1D-320*J", "1D300*J,360D0",
          "1D0*J,1D-320", "1E38,3E-38*J", "1E38,1E-42*J"})
      checked(with(arguments), false);
    for (const char* arguments :
         {"7D0*J,3D0", "-7D0*J,3D0", "7E0*J,3E0", "1D20*J,7D0", "7*J,3",
          "2147483647+J*0,3", "3D-308*J,1D308", "1D-320*J,1D308",
          "1D-320*J,3D-323", "1E-42*J,1E38", "0D0*J,1D-308", "-0D0*J,1D-308",
          // infinities, NaNs and divisions by zero
          "1D0*J,TRANSFER(9218868437227405312_8+J*0,1D0)",
          "1D0*J,TRANSFER(-4503599627370496_8+J*0,1D0)",
          "1D0*J,TRANSFER(-1_8+J*0,1D0)", "TRANSFER(-1_8+J*0,1D0),1D-308",
          "TRANSFER(9218868437227405312_8+J*0,1D0),1D-308",
          "1D300*J,0D0", "1E30*J,0E0"})
      checked(with(arguments), true);
  }
  for (const char* function :
       {"SIND", "COSD", "TAND", "COTAND", "SINPI", "COSPI", "TANPI"}) {
    checked(function + std::string("(1D300*J)"), false);
    checked(function + std::string("(-1D300*J)"), false);
    for (const char* argument :
         {"(1D0+4D0*J)", "(1E0+4E0*J)", "(1D-320*J)", "(0D0*J)"})
      checked(function + std::string(argument), true);
  }
}

// Constant expressions in other places have no such limit.
TEST(VectorSubscript, TripsOfOtherConstants) {
  Result r = run_source("      INTEGER A(9), N\n      PARAMETER (N=" +
                        slow_one("200000") + ")\n      DATA A([" +
                        slow_one("200000") + "])/7/\n"
                        "      PRINT *, N, A(1), A([" + slow_one("200000") +
                        "])\n      END\n");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           1           7           7\n");
}

// gfortran reports the first two only.
TEST(VectorSubscript, OtherShapeThanTheTarget) {
  const std::string declarations =
      "      INTEGER IA(5), IS(3), K\n      DATA IS/1,2,3/\n"
      "      IA = 1\n      K = 2\n";
  auto error = [&](const std::string& statement) {
    return run_source(declarations + "      " + statement +
                      "\n      END\n").error;
  };
  for (const char* statement : {"IA(1:3) = IA(1:K)", "IA(1:K) = IA(1:3)",
                                "IA(IS) = IA(1:K)", "IA(IS(1:K)) = IA(1:3)",
                                "IA(1:K) = IA(IS)", "IA(1:3) = IA(IS(1:K))"})
    EXPECT_NE(error(statement).find("differ: "), std::string::npos)
        << statement << error(statement);
  EXPECT_EQ(error("IA(IS(1:K)) = IA(4:5)"), "");
}

// Assignments between sections of one array, with any mix of triplets, vector
// subscripts and scalars, against a model that reads everything first.
TEST(VectorSubscript, RandomAssignments) {
  constexpr int DIMS[2] = {5, 6};
  constexpr int ROUNDS = 60;
  std::mt19937 random(7);
  auto pick = [&](int from, int to) {
    return from + static_cast<int>(random() % (to - from + 1));
  };
  for (int program = 0; program < 40; ++program) {
    std::string text = "      INTEGER M(5,6), V(4), W(4), K\n"
                       "      M = RESHAPE([(K,K=1,30)], [5,6])\n";
    std::vector<int> model;
    for (int i = 1; i <= 30; ++i) model.push_back(i);
    std::string expected;
    for (int round = 0; round < ROUNDS; ++round) {
      int shape[2] = {pick(1, 4), pick(1, 4)};
      std::string refs[2];
      std::vector<std::size_t> places[2];
      // the vectors V and W, for one dimension of the target and the value
      std::string vectors[2];
      for (int side = 0; side < 2; ++side) {
        std::vector<int> values[2];
        for (int dim = 0; dim < 2; ++dim) {
          int n = shape[dim];
          int kind = pick(0, side == 0 ? 1 : 2);
          std::string ref;
          if (kind == 0) {
            int step = n > 2 ? 1 : pick(1, 2);
            int first = pick(1, DIMS[dim] - (n - 1) * step);
            bool down = pick(0, 1) != 0;
            int last = first + (n - 1) * step;
            for (int i = 0; i < n; ++i)
              values[dim].push_back(down ? last - i*step : first + i*step);
            ref = std::to_string(values[dim].front()) + ":" +
                  std::to_string(values[dim].back()) + ":" +
                  std::to_string(down ? -step : step);
          } else {
            for (int i = 0; i < n; ++i)
              values[dim].push_back(pick(1, DIMS[dim]));
            for (int value : values[dim])
              ref += (ref.empty() ? "" : ",") + std::to_string(value);
            ref = "[" + ref + "]";
            // the target may have an element twice only in a variable
            if (side == 0 or kind == 1) {
              if (not vectors[side].empty()) {
                // one variable per side: a range that is no vector instead
                values[dim].clear();
                for (int i = 1; i <= n; ++i) values[dim].push_back(i);
                ref = "1:" + std::to_string(n);
              } else {
                std::string name = side == 0 ? "V" : "W";
                name += "(1:" + std::to_string(n) + ")";
                vectors[side] = name + " = " + ref;
                ref = name;
              }
            }
          }
          refs[side] += (dim == 0 ? "M(" : ",") + ref;
        }
        refs[side] += ")";
        for (int j : values[1])
          for (int i : values[0])
            places[side].push_back(static_cast<std::size_t>(5*(j-1) + i-1));
      }
      bool copy = pick(0, 1) != 0;
      for (const std::string& vector : vectors)
        if (not vector.empty()) text += "      " + vector + "\n";
      text += "      " + refs[0] + " =\n     & " + refs[1] +
              (copy ? "" : " + 100") + "\n";
      std::vector<int> old = model;
      for (std::size_t i = 0; i < places[0].size(); ++i)
        model[places[0][i]] = old[places[1][i]] + (copy ? 0 : 100);
      text += "      PRINT '(30(1X,I0))', M\n";
      for (int value : model) expected += " " + std::to_string(value);
      expected += "\n";
    }
    Result r = run_source(text + "      END\n");
    ASSERT_EQ(r.error, "") << text;
    ASSERT_EQ(r.out, expected) << text;
  }
}

// gather_elements and scatter_elements with elements of each size: those with
// a type of their own and the others.
TEST(ArrayLayout, ListedElements) {
  for (std::uint64_t size : {1U, 2U, 3U, 4U, 8U, 16U}) {
    std::vector<unsigned char> bytes(static_cast<std::size_t>(12 * size));
    for (std::size_t i = 0; i < bytes.size(); ++i)
      bytes[i] = static_cast<unsigned char>(i);
    std::vector<unsigned char> old = bytes;
    // of 3 * 4 elements the rows 2 and 0 of the columns 1 to 2
    std::vector<Slot> list{2 * size, 0};
    auto base = reinterpret_cast<std::uintptr_t>(bytes.data());
    const ArrayDim dims[] = {
        ArrayDim{1, 2, 2, reinterpret_cast<std::uintptr_t>(list.data())},
        ArrayDim{1, 2, 2, 3 * size}};
    ListedLayout layout{base + 3 * size, dims, 2, 1};
    std::vector<unsigned char> dense(static_cast<std::size_t>(4 * size));
    auto to = reinterpret_cast<std::uintptr_t>(dense.data());
    gather_elements(layout, to, size);
    const std::size_t places[] = {5, 3, 8, 6};
    for (std::size_t i = 0; i < dense.size(); ++i) {
      auto width = static_cast<std::size_t>(size);
      EXPECT_EQ(dense[i], old[places[i / width] * width + i % width]) << size;
    }
    std::ranges::fill(bytes, std::uint8_t{0});
    scatter_elements(layout, to, size, size);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
      std::size_t element = i / static_cast<std::size_t>(size);
      bool stored = std::ranges::find(places, element) != std::end(places);
      EXPECT_EQ(bytes[i], stored ? old[i] : 0) << size;
    }
  }
}

} // namespace f77i
