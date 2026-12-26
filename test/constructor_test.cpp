#include <sys/resource.h>

#include <cstddef>
#include <initializer_list>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ast_debug_printer.h>
#include <interp_fixture.h>

// Array constructors (ADR-063). What programs print is in test/programs
// (array_constructors, constructor_order); here are the syntax, the errors,
// the code, and what gfortran does not give a value for.

namespace f77i {

namespace {

using interp_test::disassembly;
using interp_test::Result;
using interp_test::run;

const char* const DECLARATIONS =
    "      INTEGER A(5), M(2,3), K\n"
    "      CHARACTER*3 C(3), W*5\n"
    "      COMPLEX Z\n"
    "      DATA A, M /11*1/, K /2/, C /'abc', 'def', 'ghi'/, W /'uvwxy'/\n";

// what run gives, also for what the parser refuses
Result run_source(const std::string& text) {
  try {
    return run(text);
  } catch (const syntax_error& e) {
    return Result{.error = e.what(), .status = 1};
  }
}

Result run_statements(const std::string& statements) {
  return run_source(DECLARATIONS + statements + "      END\n");
}

Result run_lines(std::initializer_list<std::string> lines) {
  return run_source(parser_test::source(lines));
}

std::string error_of(const std::string& statement) {
  return run_statements("      " + statement + "\n").error;
}

struct Case {
  std::string statement;
  std::string error;        // part of the message
};

void expect_errors(std::initializer_list<Case> cases, int status) {
  for (const Case& c : cases) {
    Result result = run_statements("      " + c.statement + "\n");
    EXPECT_EQ(result.status, status) << c.statement;
    EXPECT_NE(result.error.find("line 5: "), std::string::npos)
        << c.statement << ": " << result.error;
    EXPECT_NE(result.error.find(c.error), std::string::npos)
        << c.statement << ": " << result.error;
  }
}

// a statement of any length on continuation lines
std::string wrapped(const std::string& statement) {
  std::string text = "      " + statement.substr(0, 66) + "\n";
  for (std::size_t i = 66; i < statement.size(); i += 66)
    text += "     &" + statement.substr(i, 66) + "\n";
  return text;
}

} // namespace

// ------------------------------------------------------------------
// syntax
// ------------------------------------------------------------------

TEST(ArrayConstructor, SyntaxErrors) {
  expect_errors({
      {"PRINT *, []", "an array constructor without items needs a type"},
      {"PRINT *, (//)", "an array constructor without items needs a type"},
      {"PRINT *, (/ /)", "an array constructor without items needs a type"},
      {"PRINT *, (/1,2]", "expected '/)', found ']'"},
      {"PRINT *, [1,2/)", "unexpected ')'"},
      {"PRINT *, [1,2", "expected ']', found end of statement"},
      {"PRINT *, (/1,2)", "expected '/)', found ')'"},
      {"PRINT *, 1]", "unexpected ']'"},
      {"PRINT *, [1,]", "unexpected ']'"},
      {"PRINT *, [,1]", "unexpected ','"},
      {"PRINT *, [(I=1,2)]", "implied DO list without items"},
      {"PRINT *, [1,2,3](2)", "unexpected '('"},
      {"PRINT *, ['abc'](1:2)", "unexpected '('"},
      {"PRINT *, A[1]", "unexpected '['"},
      {"[K] = [1]", "unexpected '['"},
      {"(/K/) = 1", "unexpected '('"},
      {"READ(*,*) [K]", "READ item must be a variable"},
      {"DATA K /[1]/", "unexpected '['"},
  }, 1);
}

TEST(ArrayConstructor, Types) {
  expect_errors({
      {"PRINT *, [INTEGER*8 :: 1]", "a length is not allowed"},
      {"PRINT *, [REAL*8 :: 1]", "use REAL(kind)"},
      {"PRINT *, [COMPLEX*16 :: 1]", "a length is not allowed"},
      {"PRINT *, [CHARACTER(*) :: 'a']", "must be an expression, not '*'"},
      {"PRINT *, [CHARACTER(1.5) :: 'a']", "must be INTEGER, not REAL"},
      {"PRINT *, [CHARACTER(KIND=4) :: 'a']", "unsupported kind 4"},
      {"PRINT *, [DOUBLE COMPLEX :: 1]",
       "'DOUBLECOMPLEX' cannot be the type of an array constructor"},
      {"PRINT *, [INTEGER(3) :: 1]", "invalid kind 3 for INTEGER"},
      {"PRINT *, [REAL(K) :: 1]", "must be a constant INTEGER"},
      {"PRINT *, [Z'1F']", "BOZ constant Z'1F' is not allowed"},
      {"PRINT *, [INTEGER :: Z'1F']", "BOZ constant Z'1F' is not allowed"},
      {"PRINT *, [4Habcd]", "a Hollerith constant is not allowed"},
      {"PRINT *, [INTEGER :: 4Habcd]", "a Hollerith constant is not allowed"},
      {"PRINT *, [1,2.5]",
       "an item of type REAL in an array constructor whose first item is "
       "INTEGER"},
      {"PRINT *, [1,2_8]", "an item of type INTEGER*8"},
      {"PRINT *, [1,'a']", "an item of type CHARACTER*1"},
      {"PRINT *, [[REAL :: 1],2]", "an item of type INTEGER"},
      {"PRINT *, [INTEGER :: 'a']",
       "an item of type CHARACTER*1 in an array constructor of type INTEGER"},
      {"PRINT *, [CHARACTER(2) :: 1]", "an item of type INTEGER"},
      {"PRINT *, ['a','bc']", "different CHARACTER lengths (1 and 2)"},
      {"PRINT *, [['a','b'],['cd']]", "different CHARACTER lengths (1 and 2)"},
      {"PRINT *, [INTEGER(1) :: 300]",
       "array constructor value 300 exceeds the range of INTEGER*1"},
      {"PRINT *, [INTEGER(1) :: (1,[300],I=1,2)]", "value 300 exceeds"},
      {"PRINT *, [1/0]", "division by zero"},
  }, 1);
}

TEST(ArrayConstructor, ImpliedDo) {
  expect_errors({
      {"PRINT *, [(X, X=1,2)]", "implied DO variable 'X' must be INTEGER"},
      {"PRINT *, [(A, A=1,2)]", "'A' must be a scalar variable"},
      {"PRINT *, [(I, I=1,2.0)]", "must be INTEGER, not REAL"},
      {"PRINT *, [(I, I=1,2,0)]", "step of an implied DO cannot be zero"},
      {"PRINT *, [((I, I=1,2), I=1,2)]",
       "'I' is the variable of an implied DO within it, too"},
      {"PRINT *, [([(I, I=1,2)], I=1,2)]",
       "'I' is the variable of an implied DO within it, too"},
      {"PRINT *, [(A, I=1,[2])]", "where a scalar is needed"},
  }, 1);
  expect_errors({
      {"PRINT *, [(I, I=1,3,K-2)]", "the step of a DO loop is zero"},
      {"PRINT *, [(A(I), I=4,3*K)]", "subscript 6 of dimension 1"},
  }, 70);
  EXPECT_NE(run_lines({"IMPLICIT NONE", "PRINT *, [(I, I=1,2)]", "END"})
                .error.find("'I' has no IMPLICIT type"), std::string::npos);
}

// ------------------------------------------------------------------
// where one may be
// ------------------------------------------------------------------

TEST(ArrayConstructor, ScalarNeeded) {
  expect_errors({
      {"K = [1]", "an array constructor where a scalar is needed"},
      {"K = 1 + [1]", "where a scalar is needed"},
      {"A(1) = [1]", "where a scalar is needed"},
      {"IF ([1] .EQ. 1) K = 1", "where a scalar is needed"},
      {"STOP [1]", "where a scalar is needed"},
      {"DO WHILE ([.TRUE.])\n      END DO", "where a scalar is needed"},
  }, 1);
}

TEST(ArrayConstructor, Shapes) {
  expect_errors({
      {"PRINT *, [1,2] + [1,2,3]",
       "the shapes of an array constructor and an array constructor differ: 2 "
       "and 3 elements in dimension 1"},
      {"A = [1,2]", "the shapes of 'A' and an array constructor differ"},
      {"M = [1,2]", "2 and 1 dimensions"},
      {"PRINT *, [M(:,1:2)] + A", "the shapes of"},
  }, 1);
  expect_errors({
      {"A = [(I, I=1,K)]", "the shapes of 'A' and an array constructor "
                           "differ: 5 and 2 elements"},
      {"PRINT *, [1,2,3] + [(I, I=1,K)]", "3 and 2 elements"},
      {"PRINT *, SUM([1,2,3], [(.TRUE., I=1,K)])", "3 and 2 elements"},
  }, 70);
}

// slices B and C of the plan
TEST(ArrayConstructor, NotSupportedYet) {
  const char* const constant =
      "an array constructor in a constant expression is not supported yet";
  const char* const subscript = "an array as a subscript is not supported yet";
  expect_errors({
      {"PARAMETER (N = SUM([1,2]))", constant},
      {"PARAMETER (N = SIZE([1,2]))", constant},
      {"PARAMETER (N = SIZE(M([1,2],:)))", constant},
      {"PARAMETER (N = [1,2])", constant},
      {"DIMENSION X(SIZE([1,2]))", constant},
      {"CHARACTER*(SIZE([1,2])) X", constant},
      {"PRINT *, REAL(1, SUM([8]))", constant},
      {"DATA B(SUM([1])) /1/", "'B' is not an array"},
      {"DATA A(SUM([1])) /1/", constant},
      {"EQUIVALENCE (A(SIZE([1])), B)", constant},
      {"PRINT *, A([1,2])", subscript},
      {"A([1,2]) = 1", subscript},
      {"PRINT *, M([1,2],:)", subscript},
      {"PRINT *, SHAPE(M([1,2],:))", subscript},
      {"PRINT *, SHAPE(M(([1,2]+1)*1,:))", subscript},
      {"PRINT *, SIZE(A([1,2]))", subscript},
      {"PRINT *, SIZEOF(A([1,2]))", subscript},
      {"PRINT *, SIZEOF(C([1,2])(1:2))", subscript},
      {"PRINT *, RANK(A([1,2]))", subscript},
      {"PRINT *, SUM(A([1,2]))", subscript},
      {"READ(*,*) A([1,2])", subscript},
  }, 1);
  EXPECT_NE(run_lines({"END", "SUBROUTINE S(N)", "DIMENSION A(SUM([N,1]))",
                       "END"}).error.find(constant), std::string::npos);
  EXPECT_NE(run_lines({"END", "SUBROUTINE S(N)", "CHARACTER*(SUM([N,1])) C",
                       "END"}).error.find("is not supported yet"),
            std::string::npos);
  // whose value is a scalar
  EXPECT_EQ(run_statements("      PRINT *, A(SUM([1,2])), "
                           "SIZEOF(A(SUM([1,2]))), KIND(A([1,2]))\n").out,
            "           1                    4           4\n");
}

// ------------------------------------------------------------------
// what gfortran 16.2 does not compute, or not right
// ------------------------------------------------------------------

TEST(ArrayConstructor, RunTimeLengths) {
  EXPECT_EQ(run_statements("      PRINT *, [CHARACTER(K+1) :: 'a','bcde'],\n"
                           "     & '|', LEN([CHARACTER(-K) :: 'a'])\n").out,
            " a  bcd|           0\n");
  expect_errors({
      {"PRINT *, [(W(1:I), I=1,2)]", "different CHARACTER lengths (1 and 2)"},
      {"PRINT *, [W(1:K), W(1:3)]", "different CHARACTER lengths (2 and 3)"},
      {"PRINT *, [C(1:K)(1:K), C(1)]",
       "different CHARACTER lengths (2 and 3)"},
  }, 70);
}

// gfortran prints 0.5*88 for the second value: the loop in the argument of SUM
// makes it forget the variable of the outer one
TEST(ArrayConstructor, VariableAfterAnotherLoop) {
  EXPECT_EQ(run_lines({"J = 88", "K = 1",
                       "PRINT '(2F6.2)', "
                       "[(SUM([(1.5, I=1,K)]), J*0.5, J=2,2)]", "END"}).out,
            "  1.50  1.00\n");
}

TEST(ArrayConstructor, LoopsAtTheLimits) {
  EXPECT_EQ(run_lines({"INTEGER*8 I", "PRINT *, [(I, I=9223372036854775806_8,"
                       "9223372036854775807_8)]", "END"}).out,
            "  9223372036854775806  9223372036854775807\n");
  EXPECT_EQ(run_lines({"INTEGER*1 I", "PRINT *, SIZE([(I, I=-127_1,127_1)])",
                       "END"}).out, "         255\n");
  EXPECT_NE(error_of("PRINT *, SUM([(I, I=1,2000000000)])")
                .find("has more than 4294967295 bytes"), std::string::npos);
}

// The variable of a loop hides a dummy argument, also of a statement function.
TEST(ArrayConstructor, HiddenNames) {
  EXPECT_EQ(run_lines({"F(I) = SUM([(I, I=1,3)]) + I",
                       "G(I) = SUM([(I*J, J=I,I+1)])",
                       "PRINT '(6F5.0)', [(F(I), G(I), I=1,3)]", "CALL S(5)",
                       "END", "SUBROUTINE S(N)",
                       "PRINT '(5I3)', [(N, N=1,2)], N, [(N, N=N,N+1)]",
                       "END"}).out,
            "   7.   3.   8.  10.   9.  21.\n  1  2  5  5  6\n");
  // the variable of the loop exists in the constructor only: the body of a
  // statement function has the I of the program, as an external function has
  // that of COMMON (gfortran: 11 22 33 and 11 12 13 for the first two)
  EXPECT_EQ(run_lines({"COMMON /C/ I", "SF(J) = J*10 + I", "I = 77",
                       "PRINT '(3F5.0)', [(SF(I), I=1,3)], [(SF(1), I=1,3)]",
                       "PRINT '(3F5.0)', [(F(I), I=1,3)]", "PRINT *, I", "END",
                       "FUNCTION F(J)", "COMMON /C/ I", "F = J*10 + I",
                       "END"}).out,
            "  87.  97. 107.\n  87.  87.  87.\n  87.  97. 107.\n"
            "          77\n");
}

// ------------------------------------------------------------------
// code and resources
// ------------------------------------------------------------------

// constant items need no loop; an implied DO frees temporary texts only if its
// items make some
TEST(ArrayConstructor, Code) {
  EXPECT_EQ(disassembly({"INTEGER A(2), K", "COMMON /C/ K",
                         "A = [(I*K, I=1,2)]", "END"}),
            "000000     3  BUILD        1 ; an array constructor\n"
            "000003     |  CONST_I      1\n"
            "000005     |  CONST_I      2\n"
            "000007     |  CONST_I      1\n"
            "000009     |  MARK         32 1 1 ; implied DO+24\n"
            "000013     |  DO_I         8 16 4 -> 29 ; implied DO\n"
            "000018     |  LOAD_I4      8 ; implied DO\n"
            "000020     |  LOAD_I4      56 ; /C/\n"
            "000022     |  MUL_I4\n"
            "000023     |  APPEND       1 ; an array constructor\n"
            "000025     |  NEXT_I4      8 16 -> 18 ; implied DO\n"
            "000029     |  BUILT        1 ; an array constructor\n"
            "000031     |  COPY         0 1 ; A = an array constructor\n"
            "000034     |  FREE_TEMPS\n"
            "000035     |  HALT\n");
  std::string text = disassembly({"PRINT *, [(SUM([I,1]), I=1,2)]", "END"});
  EXPECT_NE(text.find("FREE_TRIP "), std::string::npos);
  // the shape is known: nothing is computed
  text = disassembly({"PRINT *, SIZE([NF(1),NF(2)])", "END",
                      "FUNCTION NF(I)", "NF = I", "END"});
  EXPECT_EQ(text.find("CALL "), std::string::npos);
  EXPECT_EQ(text.find("BUILD "), std::string::npos);
}

TEST(ArrayConstructor, PrintedTree) {
  Config config;
  Lexer lexer(config);
  std::vector<Token> tokens = lexer.tokenize(
      "      PRINT *, [CHARACTER(K) :: (C, I=1,2)]\n      END\n");
  lexer.append_eof(tokens);
  std::ostringstream out;
  Parser parser(tokens);
  ASTPrinter().print(out, parser.parse().get());
  for (const char* part :
       {"ArrayConstructor { type=CHARACTER*(*), typed=true }", "length:",
        "items:", "ImpliedDo"})
    EXPECT_NE(out.str().find(part), std::string::npos) << part;
}

// Deep nesting is an error, wide lists are not (ADR-045).
TEST(ArrayConstructor, Depth) {
  auto nested = [](int depth) {
    return run_source(wrapped("PRINT *, SUM(" + std::string(depth, '[') +
                              "1,2" + std::string(depth, ']') + ")") +
                      "      END\n");
  };
  EXPECT_EQ(nested(400).out, "           3\n");
  EXPECT_NE(nested(20000).error.find("nested too deeply"), std::string::npos);
  std::string loops;
  for (int i = 0; i < 3000; ++i)
    loops += "(J, J=1,2),";
  EXPECT_EQ(run_source(wrapped("PRINT *, SUM([" + loops + "1])") +
                       "      END\n").out, "        9001\n");
}

TEST(ArrayConstructor, LinearTime) {
  auto program = [](int count) {
    std::string sum = "PRINT *, SUM([K,1]";
    std::string list = "PRINT *, SUM([1";
    for (int i = 0; i < count; ++i) {
      sum += "+[K,2]";
      list += ",[K,(J, J=1,2)]";
    }
    return wrapped(sum + ")") + wrapped(list + "])") + "      END\n";
  };
  std::string small = program(500);
  std::string large = program(2000);
  parser_test::expect_linear_time([&] { run(small); }, [&] { run(large); },
                                  "array constructors");
}

namespace {

// the most memory the process has had, in KB
long peak() {
  rusage usage{};
  ::getrusage(RUSAGE_SELF, &usage);
  // bytes on macOS
#ifdef __APPLE__
  return usage.ru_maxrss / 1024;
#else
  return usage.ru_maxrss;
#endif
}

} // namespace

// What a trip needs is freed after it: all of them would need 300 MB.
TEST(ArrayConstructor, MemoryOfTrips) {
  long before = peak();
  EXPECT_EQ(run_lines({"CHARACTER*1000 W", "W = 'ab'",
                       "N=SUM([(LEN(W//W(1:MOD(I,9)+1))+SUM([(J,J=1,9)]),"
                       "I=1,300000)])", "PRINT *, N", "END"}).out,
            "   314999994\n");
  EXPECT_LT(peak() - before, 100 * 1024);
}

// The memory that a growing array had before is freed: 490 MB of texts whose
// number the loop does not tell need about 630 MB, else it would be 970. They
// must be as large for the last moves to be of blocks from mmap
// (TempText::LARGE), since malloc may keep smaller ones.
TEST(ArrayConstructor, MemoryOfMoves) {
  long before = peak();
  EXPECT_EQ(run_lines({"CHARACTER*8000 W(2)", "W = 'ab'", "N = 41000",
                       "PRINT *, SIZE([(W(1:1+MOD(I,2)), I=1,N)])",
                       "END"}).out,
            "       61500\n");
  EXPECT_LT(peak() - before, 800 * 1024);
}

// If each trip adds as many elements the memory is there before the first one,
// or an error, and then no item is computed.
TEST(ArrayConstructor, MemoryOfCountedTrips) {
  long before = peak();
  for (const char* items : {"(NF(I), I=1,N)", "(1, [NF(I),J], I=N,-N,-1)",
                            "((NF(I), J=1,4), I=1,N,2)"}) {
    Result r = run_lines({"N = 2000000000",
                          "M = SUM([" + std::string(items) + "])", "END",
                          "FUNCTION NF(I)", "PRINT *, I", "NF = I", "END"});
    EXPECT_EQ(r.out, "") << items;
    EXPECT_EQ(r.error, "line 2: an array constructor has more than "
                       "4294967295 bytes") << items;
  }
  EXPECT_LT(peak() - before, 50 * 1024);
  // the items are few after all, or none
  EXPECT_EQ(run_lines({"INTEGER A(2)", "N = 200000", "K = 0",
                       "PRINT *, SIZE([1,(A(2:MOD(I,2)), I=1,N)])",
                       "PRINT *, SIZE([INTEGER :: ((J, J=1,K), I=1,N)])",
                       "END"}).out,
            "           1\n           0\n");
  EXPECT_EQ(run_lines({"K = 0", "PRINT *, [(1, I=1,3,K)]", "END"}).error,
            "line 2: the step of a DO loop is zero");
}

// The array moves while the items need memory of their own, nested arrays
// among them, which move too.
TEST(ArrayConstructor, ItemsWhileItMoves) {
  EXPECT_EQ(run_source(
                "      CHARACTER*9 W\n      INTEGER A(3)\n"
                "      A = [1,2,3]\n      W = 'abc'\n      N = 3000\n" +
                wrapped("PRINT *, SUM([(SUM([(A(1:MOD(J,4)), J=1,MOD(I,50))])"
                        ", LEN_TRIM(W//W(1:3)), A(1:MOD(I,3)), [INTEGER :: "
                        "(A(1:MOD(J,3))*1.5, J=1,MOD(I,40))], I=1,N)])") +
                "      END\n").out,
            "      322135\n");
}

} // namespace f77i
