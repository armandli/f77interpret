#include <cstddef>

#include <chrono>
#include <initializer_list>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ast.h>
#include <ast_debug_printer.h>
#include <parser.h>
#include <symbol_table.h>

#include <parser_fixture.h>

// Specification statements and intrinsic typing (parser slice B). Expected
// acceptance, rejection and kinds come from gfortran -std=legacy.

namespace f77i {

using parser_test::expr_type;
using parser_test::sexpr;
using parser_test::source;

namespace {

struct ErrorCase {
  std::initializer_list<std::string> lines;
  const char* error;
};

const SymbolTable& symbols(const TransUnit& tu, std::size_t unit = 0) {
  const ASTNode* u = tu.units.at(unit);
  if (auto* p = dynamic_cast<const Prog*>(u)) return p->symbols;
  if (auto* p = dynamic_cast<const Sub*>(u)) return p->symbols;
  if (auto* p = dynamic_cast<const Function*>(u)) return p->symbols;
  return dynamic_cast<const BlockData*>(u)->symbols;
}

template <typename T>
std::vector<const T*> nodes_of(const CmpStmt& body) {
  std::vector<const T*> out;
  for (const ASTNode* node : body.stmts)
    if (auto* n = dynamic_cast<const T*>(node)) out.push_back(n);
  return out;
}

std::string dims_of(const SymbolTable& st, const char* name) {
  std::string out;
  for (const ASTNode* dim : *st.find(name)->get().dims)
    out += (out.empty() ? "" : ",") + sexpr(dim);
  return out;
}

std::string list(const std::vector<ASTNode*>& nodes) {
  std::string out;
  for (const ASTNode* node : nodes)
    out += (out.empty() ? "" : " ") + sexpr(node);
  return out;
}

} // namespace

struct ParserSpecTest : ParserTest {
protected:
  void expect_errors(std::initializer_list<ErrorCase> cases) {
    for (const ErrorCase& c : cases) {
      std::vector<std::string> lines(c.lines);
      lines.push_back("END");
      std::string text;
      for (const std::string& line : lines)
        text += source({line});
      EXPECT_EQ(error_of(text), c.error) << text;
    }
  }

  std::string printed() {
    std::ostringstream out;
    ASTPrinter().print(out, mTree.get());
    return out.str();
  }
};

// ============================================================
// Type statements
// ============================================================

TEST_F(ParserSpecTest, CharacterLengthForms) {
  mTree = parse(source({
    "CHARACTER*(2*3) A", "PARAMETER (L = 4)", "CHARACTER*(L+1) B",
    "CHARACTER S*(3), T*4, U*(2+1)", "CHARACTER*0 Z", "CHARACTER*(-1) W",
    "END",
  }));
  const SymbolTable& st = symbols(*mTree);
  EXPECT_EQ(st.type_of("A").size, 6u);
  EXPECT_EQ(st.type_of("B").size, 5u);
  EXPECT_EQ(st.type_of("S").size, 3u);
  EXPECT_EQ(st.type_of("T").size, 4u);
  EXPECT_EQ(st.type_of("U").size, 3u);
  EXPECT_EQ(st.type_of("Z").size, 0u);
  EXPECT_EQ(st.type_of("W").size, 0u);
  expect_errors({
    {{"CHARACTER*(M) C"},
     "line 1: CHARACTER length must be a constant INTEGER expression"},
    {{"SUBROUTINE SB(C, N)", "CHARACTER*(N) C"},
     "line 2: CHARACTER length must be a constant INTEGER expression"},
  });
}

// Constant arithmetic is checked against the INTEGER kind's range instead
// of overflowing (gfortran: "exceeds the range of INTEGER(4)").
TEST_F(ParserSpecTest, ConstantOverflowThrows) {
  expect_errors({
    {{"CHARACTER*(10**30) S"},
     "line 1: constant expression exceeds the range of INTEGER*4"},
    {{"PARAMETER (N = 2147483647)", "CHARACTER*(N+1) S"},
     "line 2: constant expression exceeds the range of INTEGER*4"},
    {{"PARAMETER (N = 3037000500)"},
     "line 1: integer constant 3037000500 is too big for INTEGER*4"},
    {{"CHARACTER*99999999999999999999999 S"},
     "line 1: integer constant 99999999999999999999999 is too big for "
     "INTEGER*4"},
    {{"INTEGER*2 X", "PARAMETER (X = 70000)"},
     "line 2: PARAMETER 'X' value 70000 exceeds the range of INTEGER*2"},
    // a REAL value is truncated to the PARAMETER's kind
    {{"INTEGER*2 N", "PARAMETER (N = 40000.0)"},
     "line 2: PARAMETER 'N' value exceeds the range of INTEGER*2"},
    {{"PARAMETER (N = 1.0E10)"},
     "line 1: PARAMETER 'N' value exceeds the range of INTEGER*4"},
    {{"PARAMETER (N = MOD(5, 0))"}, "line 1: MOD argument P must not be zero"},
    {{"PARAMETER (N = 1 / 0)"},
     "line 1: division by zero in a constant expression"},
    {{"PARAMETER (N = 0 ** (-1))"},
     "line 1: division by zero in a constant expression"},
    {{"PARAMETER (X = 1.0 / 0.0)"},
     "line 1: division by zero in a constant expression"},
    // a PARAMETER is read with its own type: N is 0, X is 0.0
    {{"INTEGER N", "PARAMETER (N = 0.5)", "PARAMETER (X = 1.0/N)"},
     "line 3: division by zero in a constant expression"},
    {{"REAL X", "PARAMETER (X = 1.0D-50)", "PARAMETER (Y = 1.0/X)"},
     "line 3: division by zero in a constant expression"},
    // the quotient is not folded but the zero divisor is found
    {{"COMPLEX C", "PARAMETER (C = (1.0,2.0) / 0.0)"},
     "line 2: division by zero in a constant expression"},
    {{"LOGICAL L", "PARAMETER (L = 1.0/0.0 .GT. 1.0)"},
     "line 2: division by zero in a constant expression"},
    {{"PARAMETER (X = 2.0**(-1)/0.0)"},
     "line 1: division by zero in a constant expression"},
    // zero divisors from intrinsics, a COMPLEX literal and an array bound
    {{"PARAMETER (X = 1.0/MOD(4,2))"},
     "line 1: division by zero in a constant expression"},
    {{"PARAMETER (X = 1.0/INT(0.5))"},
     "line 1: division by zero in a constant expression"},
    {{"PARAMETER (X = 1.0/REAL(0))"},
     "line 1: division by zero in a constant expression"},
    {{"PARAMETER (X = 1.0/ABS(0.0))"},
     "line 1: division by zero in a constant expression"},
    {{"COMPLEX C", "PARAMETER (C = (1.0,0.0)/(0.0,0.0))"},
     "line 2: division by zero in a constant expression"},
    {{"REAL A(1/0)"}, "line 1: division by zero in a constant expression"},
    // INTEGER N = 2.5 is 2, so M is 4
    {{"INTEGER N", "PARAMETER (N = 2.5)", "PARAMETER (M = N * 2.0)",
      "INTEGER A(5)", "DATA A /M*1/"},
     "line 5: DATA statement has more variables than values"},
    // a default REAL literal has float precision: 2147483648.0
    {{"PARAMETER (N = 2147483647.9)"},
     "line 1: PARAMETER 'N' value exceeds the range of INTEGER*4"},
  });
  EXPECT_EQ(error_of(source({"INTEGER N", "PARAMETER (N = 2.5)",
                             "PARAMETER (M = N * 2.0)", "INTEGER A(4)",
                             "DATA A /M*1/", "END"})), "");
  // HUGE(1.0) stays finite: round to nearest keeps it below the midpoint
  // to the next power of two
  EXPECT_EQ(error_of(source({"REAL Y", "PARAMETER (Y = 3.4028235E38)",
                             "INTEGER N", "PARAMETER (N = Y/1.0E30)",
                             "PARAMETER (Z = 1.0/(1.0/3.4028235E38))",
                             "END"})), "");
  // overflow to infinity is accepted, as gfortran -std=legacy does
  EXPECT_EQ(error_of(source({"PARAMETER (X = 1.0E38 * 10.0)", "END"})), "");
  // -2147483649.0 rounds to -2147483648.0 as a default REAL
  EXPECT_EQ(error_of(source({"PARAMETER (N = -2147483649.0)", "END"})), "");
  // INTEGER*8 arithmetic has the 64-bit range
  EXPECT_EQ(error_of(source({"INTEGER*8 N, M", "PARAMETER (N = 2147483647)",
                             "PARAMETER (M = N * 4)", "END"})), "");
}

// gfortran folds INTEGER intrinsics of constants in PARAMETER values.
TEST_F(ParserSpecTest, ConstantIntrinsicsFold) {
  mTree = parse(source({
    "PARAMETER (N1 = LEN('abc'), M1 = MAX(2, 3), K1 = MOD(7, 4))",
    "PARAMETER (J1 = ICHAR('A'), I2 = INT(2.7), I3 = NINT(2.7))",
    "PARAMETER (I4 = ISIGN(3, -1), I5 = IDIM(5, 2), I6 = ABS(-4))",
    "PARAMETER (L2 = 2.9, M2 = MIN0(7, I6, 5))",
    "PARAMETER (N3 = MOD(-7, 3), N4 = MOD(7, -3), N5 = NINT(-2.5))",
    "PARAMETER (N6 = INT(-3.9), N7 = ISIGN(-5, 2), L3 = -2.7)",
    "INTEGER*8 N8", "PARAMETER (N8 = 3.0E10, M8 = N8 / 1000000000)",
    "CHARACTER*5 C", "PARAMETER (M9 = LEN(C))",
    "CHARACTER*(N3+10) B3", "CHARACTER*(N4+10) B4", "CHARACTER*(N5+10) B5",
    "CHARACTER*(N6+10) B6", "CHARACTER*(N7) B7", "CHARACTER*(L3+10) B8",
    "CHARACTER*(M8) B9", "CHARACTER*(M9) C9",
    "PARAMETER (N10 = 2.5 * 2 - 1.0 / 4.0)", "CHARACTER*(N10) C10",
    "CHARACTER*(N1) A1", "CHARACTER*(M1) A2", "CHARACTER*(K1) A3",
    "CHARACTER*(J1) A4", "CHARACTER*(I2) A5", "CHARACTER*(I3) A6",
    "CHARACTER*(I4) A7", "CHARACTER*(I5) A8", "CHARACTER*(I6) A9",
    "CHARACTER*(L2) B1", "CHARACTER*(M2) B2", "END",
  }));
  const SymbolTable& st = symbols(*mTree);
  struct Case { const char* name; std::size_t size; };
  const Case cases[] = {
    {"A1", 3}, {"A2", 3}, {"A3", 3}, {"A4", 65}, {"A5", 2}, {"A6", 3},
    {"A7", 0}, {"A8", 3}, {"A9", 4}, {"B1", 2}, {"B2", 4},
    // MOD(-7, 3) = -1, MOD(7, -3) = 1, NINT(-2.5) = -3, INT(-3.9) = -3,
    // ISIGN(-5, 2) = 5, -2.7 as INTEGER = -2, 3.0E10 / 10**9 = 30
    {"B3", 9}, {"B4", 11}, {"B5", 7}, {"B6", 7}, {"B7", 5}, {"B8", 8},
    {"B9", 30}, {"C9", 5}, {"C10", 4},
  };
  for (const Case& c : cases)
    EXPECT_EQ(st.type_of(c.name).size, c.size) << c.name;
}

TEST_F(ParserSpecTest, DoubleComplexIsComplex16) {
  mTree = parse(source({
    "DOUBLE COMPLEX Z", "DOUBLE = 1.0", "END",
    "DOUBLE COMPLEX FUNCTION F(X)", "END",
  }));
  FunType z = symbols(*mTree).type_of("Z");
  EXPECT_EQ(z.type, TY::COMPLEX);
  EXPECT_EQ(z.size, 16u);
  EXPECT_EQ(sexpr(dynamic_cast<Assign*>(body(*mTree).stmts.at(1))->variable),
            "DOUBLE");
  auto* f = dynamic_cast<Function*>(mTree->units.at(1));
  ASSERT_NE(f, nullptr);
  EXPECT_EQ(f->return_type.type, TY::COMPLEX);
  EXPECT_EQ(f->return_type.size, 16u);
}

TEST_F(ParserSpecTest, TypeStatementInitializersAreData) {
  mTree = parse(source({
    "INTEGER X/5/, Y(3)/1,2,3/", "CHARACTER*4 C/'AB'/", "END",
  }));
  const CmpStmt& b = body(*mTree);
  ASSERT_EQ(b.stmts.size(), 6u);
  auto* data = dynamic_cast<Data*>(b.stmts[1]);
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(list(data->variables), "X");
  EXPECT_EQ(list(data->values), "5");
  EXPECT_NE(dynamic_cast<Decl*>(b.stmts[2]), nullptr);
  EXPECT_EQ(list(dynamic_cast<Data*>(b.stmts[3])->values), "1 2 3");
  EXPECT_EQ(list(dynamic_cast<Data*>(b.stmts[5])->values), "'AB'");
  expect_errors({
    {{"INTEGER Y(3)/1,2/"},
     "line 1: DATA statement has more variables than values"},
    {{"SUBROUTINE S(X)", "INTEGER X/1/"},
     "line 2: dummy argument 'X' cannot appear in DATA"},
  });
}

TEST_F(ParserSpecTest, AssumedLengthNeedsDummyParameterOrResult) {
  EXPECT_EQ(error_of(source({"SUBROUTINE SB(S)", "CHARACTER*(*) S, P",
                             "PARAMETER (P = 'ABC')", "END",
                             "CHARACTER*(*) FUNCTION F(X)", "END",
                             "FUNCTION G(X)", "CHARACTER*(*) G", "END"})),
            "");
  expect_errors({
    {{"CHARACTER*(*) S"},
     "line 1: 'S' of length (*) must be a dummy argument, PARAMETER or a "
     "function result"},
  });
}

// ============================================================
// Array declarators
// ============================================================

TEST_F(ParserSpecTest, LowerUpperBounds) {
  mTree = parse(source({"REAL A(0:10, -5:-1, 3)", "END"}));
  EXPECT_EQ(dims_of(symbols(*mTree), "A"),
            "0:10,(neg 5):(neg 1),3");
  auto* decl = dynamic_cast<Decl*>(body(*mTree).stmts.at(0));
  ASSERT_NE(decl, nullptr);
  ASSERT_EQ(decl->sizes->indexes.size(), 3u);
  auto* third = dynamic_cast<Bound*>(decl->sizes->indexes[2]);
  ASSERT_NE(third, nullptr);
  EXPECT_EQ(third->lower, nullptr);
}

TEST_F(ParserSpecTest, AssumedSizeArrays) {
  mTree = parse(source({
    "SUBROUTINE S(A, C, N)", "REAL A(N, *), C(2:*)", "END",
  }));
  EXPECT_EQ(dims_of(symbols(*mTree), "A"), "N,*");
  EXPECT_EQ(dims_of(symbols(*mTree), "C"), "2:*");
  expect_errors({
    {{"REAL B(*)"}, "line 1: assumed-size array 'B' must be a dummy argument"},
    {{"SUBROUTINE S(A, N)", "REAL A(*, N)"},
     "line 2: '*' may only be the upper bound of the last dimension"},
    {{"SUBROUTINE S(A)", "REAL A(*:3)"},
     "line 2: '*' may only be the upper bound of the last dimension"},
  });
}

// gfortran accepts adjustable and automatic arrays in subprograms when the
// bounds use dummy arguments, COMMON variables or constants.
TEST_F(ParserSpecTest, NonConstantBounds) {
  EXPECT_EQ(error_of(source({
    "SUBROUTINE S1(A, M)", "REAL A(M), B(M+1)", "INTEGER M", "END",
    "SUBROUTINE S2", "COMMON N", "REAL B(N)", "END",
    "SUBROUTINE S3", "REAL B(N)", "COMMON N", "END",
  })), "");
  expect_errors({
    {{"SUBROUTINE S(M)", "REAL B(N)"},
     "line 2: 'N' in an array bound must be a constant, dummy argument or "
     "COMMON variable"},
    {{"COMMON N", "REAL B(N)"},
     "line 2: array 'B' has non-constant bounds outside a subprogram"},
    // gfortran: "Symbol 'm' already has basic type of INTEGER"
    {{"SUBROUTINE S(A, M)", "REAL A(M)", "REAL M"},
     "line 3: 'M' already has the implicit type INTEGER from an earlier "
     "use; declare it REAL before that"},
    {{"SUBROUTINE S(A, M)", "IMPLICIT NONE", "REAL A(M)"},
     "line 3: 'M' in an array bound must be INTEGER"},
    {{"REAL A(2.0)"}, "line 1: bounds of array 'A' must be INTEGER"},
  });
}

TEST_F(ParserSpecTest, RankLimitIsFifteen) {
  EXPECT_EQ(error_of(source({"REAL A(1,2,3,4,5,6,7,8,9,10,11,12,13,14,15)",
                             "END"})), "");
  EXPECT_EQ(error_of(source({"REAL A(1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16)",
                             "END"})),
            "line 1: array 'A' has more than 15 dimensions");
}

TEST_F(ParserSpecTest, DimensionStatement) {
  mTree = parse(source({
    "DIMENSION A(10), B(2, 0:3)", "INTEGER A", "END",
  }));
  auto dims = nodes_of<Dimension>(body(*mTree));
  ASSERT_EQ(dims.size(), 2u);
  EXPECT_EQ(dims[0]->variable, "A");
  EXPECT_EQ(dims[1]->dimensions.size(), 2u);
  const SymbolTable& st = symbols(*mTree);
  EXPECT_TRUE(st.is_array("A"));
  EXPECT_EQ(st.type_of("A").type, TY::INTEGER);
  EXPECT_EQ(dims_of(st, "B"), "2,0:3");
  expect_errors({
    {{"REAL A(10)", "DIMENSION A(5)"}, "line 2: 'A' is already dimensioned"},
    {{"DIMENSION A(5)", "REAL A(5)"}, "line 2: 'A' is already dimensioned"},
    {{"DIMENSION A"}, "line 1: DIMENSION needs bounds for 'A'"},
  });
}

// ============================================================
// IMPLICIT
// ============================================================

TEST_F(ParserSpecTest, ImplicitTypes) {
  mTree = parse(source({
    "IMPLICIT CHARACTER*8 (S), DOUBLE PRECISION (D), DOUBLE COMPLEX (Z)",
    "IMPLICIT LOGICAL*1 (L), INTEGER*2 (I-K), REAL (A-C, X)",
    "N = 1", "END",
  }));
  const SymbolTable& st = symbols(*mTree);
  struct Case { const char* name; TY type; std::size_t size; };
  const Case cases[] = {
    {"SX", TY::CHARACTER, 8}, {"DX", TY::DOUBLE, 8}, {"ZZ", TY::COMPLEX, 16},
    {"L", TY::LOGICAL, 1}, {"J", TY::INTEGER, 2}, {"N", TY::INTEGER, 4},
    {"B", TY::REAL, 4}, {"E", TY::REAL, 4},
  };
  for (const Case& c : cases) {
    EXPECT_EQ(st.type_of(c.name).type, c.type) << c.name;
    EXPECT_EQ(st.type_of(c.name).size, c.size) << c.name;
  }
  auto implicits = nodes_of<Implicit>(body(*mTree));
  ASSERT_EQ(implicits.size(), 2u);
  ASSERT_EQ(implicits[1]->specs.size(), 4u);
  EXPECT_EQ(implicits[1]->specs[1].first, 'I');
  EXPECT_EQ(implicits[1]->specs[1].last, 'K');
  EXPECT_FALSE(implicits[1]->none);
  EXPECT_NE(printed().find("Implicit { specs=[LOGICAL*1 L, INTEGER*2 I-K, "
                           "REAL A-C, REAL X] }"), std::string::npos);
}

TEST_F(ParserSpecTest, ImplicitAppliesToLaterNamesAndFunctionResult) {
  mTree = parse(source({
    "FUNCTION F(X)", "IMPLICIT INTEGER (F, X)", "F = X", "END",
  }));
  auto* f = dynamic_cast<Function*>(mTree->units.at(0));
  EXPECT_EQ(f->return_type.type, TY::INTEGER);
  auto* assign = dynamic_cast<Assign*>(f->body.stmts.at(1));
  EXPECT_EQ(expr_type(assign->expr).type, TY::INTEGER);
}

TEST_F(ParserSpecTest, ImplicitNone) {
  mTree = parse(source({"IMPLICIT NONE", "INTEGER I", "END"}));
  auto implicits = nodes_of<Implicit>(body(*mTree));
  ASSERT_EQ(implicits.size(), 1u);
  EXPECT_TRUE(implicits[0]->none);
  EXPECT_TRUE(implicits[0]->specs.empty());
  EXPECT_EQ(symbols(*mTree).type_of("X").type, TY::UNKNOWN);
  EXPECT_EQ(symbols(*mTree).type_of("I").type, TY::INTEGER);
}

TEST_F(ParserSpecTest, ImplicitErrors) {
  EXPECT_EQ(error_of(source({"PARAMETER (N = 1)", "IMPLICIT REAL (A-H)",
                             "END"})), "");
  expect_errors({
    {{"IMPLICIT INTEGER (A-C)", "IMPLICIT REAL (B)"},
     "line 2: letter 'B' already has an IMPLICIT type"},
    {{"IMPLICIT REAL (A-B, B-C)"},
     "line 1: letter 'B' already has an IMPLICIT type"},
    {{"IMPLICIT NONE", "IMPLICIT REAL (B)"},
     "line 2: IMPLICIT after IMPLICIT NONE"},
    {{"IMPLICIT REAL (B)", "IMPLICIT NONE"},
     "line 2: IMPLICIT NONE after an IMPLICIT type"},
    {{"IMPLICIT NONE, REAL (A)"}, "line 1: expected a type, found 'NONE'"},
    {{"IMPLICIT REAL (C-A)"},
     "line 1: letter range C-A is not in alphabetical order"},
    {{"IMPLICIT REAL (AB)"}, "line 1: expected a letter, found 'AB'"},
    {{"IMPLICIT INTEGER*3 (A)"}, "line 1: unsupported kind INTEGER*3"},
    {{"REAL Y", "IMPLICIT INTEGER (X)"},
     "line 2: IMPLICIT must precede all other specification statements "
     "except PARAMETER"},
    {{"X = 1", "IMPLICIT INTEGER (X)"},
     "line 2: IMPLICIT must precede all other specification statements "
     "except PARAMETER"},
    {{"PARAMETER (N = 5)", "IMPLICIT REAL (N)"},
     "line 2: IMPLICIT changes the type of PARAMETER 'N'"},
  });
}

// ============================================================
// PARAMETER
// ============================================================

TEST_F(ParserSpecTest, ParameterConstants) {
  mTree = parse(source({
    "CHARACTER*(*) C", "PARAMETER (N = 2, M = N + 1)",
    "PARAMETER (X = SQRT(2.0), C = 'AB' // 'C', L = .TRUE.)",
    "INTEGER A(M)", "INTEGER N", "Y = N * X", "END",
  }));
  const SymbolTable& st = symbols(*mTree);
  EXPECT_TRUE(st.find("N")->get().is_param());
  EXPECT_EQ(sexpr(st.find("M")->get().param->value), "(+ N 1)");
  // the folded value is cached on the Param node
  EXPECT_EQ(st.find("M")->get().param->int_value, 3);
  EXPECT_EQ(st.find("C")->get().param->int_value, std::nullopt);
  EXPECT_EQ(st.type_of("C").type, TY::CHARACTER);
  EXPECT_EQ(st.type_of("C").size, 3u);
  // gfortran converts a LOGICAL value for an implicitly INTEGER constant
  EXPECT_EQ(st.type_of("L").type, TY::INTEGER);
  EXPECT_EQ(dims_of(st, "A"), "M");
  auto params = nodes_of<Param>(body(*mTree));
  ASSERT_EQ(params.size(), 5u);
  EXPECT_EQ(params[1]->name, "M");
  EXPECT_EQ(params[1]->type.type, TY::INTEGER);
  EXPECT_EQ(params[3]->type.size, 3u);
  EXPECT_NE(printed().find("Param { name=\"C\", type=CHARACTER*3 }"),
            std::string::npos);
}

TEST_F(ParserSpecTest, ParameterErrors) {
  expect_errors({
    {{"PARAMETER (N = 5)", "N = 3"},
     "line 2: PARAMETER 'N' cannot be assigned"},
    {{"PARAMETER (N = 5)", "N(1) = 3"},
     "line 2: PARAMETER 'N' cannot be assigned"},
    {{"PARAMETER (Y = Z)"}, "line 1: PARAMETER 'Y': 'Z' is not a constant"},
    {{"PARAMETER (Y = F(2.0))"},
     "line 1: PARAMETER 'Y': 'F' is not an intrinsic function"},
    {{"EXTERNAL SQRT", "PARAMETER (Y = SQRT(2.0))"},
     "line 2: PARAMETER 'Y': 'SQRT' is not an intrinsic function"},
    {{"SUBROUTINE S(N)", "PARAMETER (M = N)"},
     "line 2: PARAMETER 'M': 'N' is not a constant"},
    {{"PARAMETER (N = 2)", "PARAMETER (N = 3)"},
     "line 2: 'N' is already a PARAMETER"},
    {{"SUBROUTINE S(A)", "PARAMETER (A = 1.0)"},
     "line 2: PARAMETER 'A' must not be a dummy argument"},
    {{"INTEGER A(3)", "PARAMETER (A = 1)"},
     "line 2: PARAMETER 'A' must not be an array"},
    {{"PARAMETER (N = 5)", "DIMENSION N(3)"},
     "line 2: PARAMETER 'N' cannot be an array"},
    {{"PARAMETER (N = 5)", "REAL N"},
     "line 2: PARAMETER 'N' already has type INTEGER"},
    {{"PARAMETER (X = 'AB')"},
     "line 1: PARAMETER 'X' of type REAL cannot have a CHARACTER value"},
    {{"PARAMETER (R = .TRUE.)"},
     "line 1: PARAMETER 'R' of type REAL cannot have a LOGICAL value"},
    {{"CHARACTER*2 C", "PARAMETER (C = 1)"},
     "line 2: PARAMETER 'C' of type CHARACTER cannot have an INTEGER value"},
    {{"IMPLICIT NONE", "PARAMETER (N = 1)"},
     "line 2: PARAMETER 'N' has no type"},
    {{"DATA X /1.0/", "PARAMETER (X = 1.0)"},
     "line 2: PARAMETER 'X' must not be a variable in DATA"},
  });
  EXPECT_EQ(error_of(source({"PARAMETER (N = 5)", "INTEGER N", "LOGICAL L",
                             "PARAMETER (L = 1)", "END"})), "");
}

// ============================================================
// COMMON, EQUIVALENCE
// ============================================================

TEST_F(ParserSpecTest, CommonBlocks) {
  mTree = parse(source({
    "COMMON /B1/ X, Y(10) /B2/ Z, // W", "COMMON X2", "COMMON /B1/ V",
    "END",
  }));
  const CmpStmt& b = body(*mTree);
  ASSERT_EQ(b.stmts.size(), 6u);
  auto* dim = dynamic_cast<Dimension*>(b.stmts[0]);
  ASSERT_NE(dim, nullptr);
  EXPECT_EQ(dim->variable, "Y");
  auto commons = nodes_of<Common>(b);
  ASSERT_EQ(commons.size(), 5u);
  const char* names[] = {"B1", "B2", "", "", "B1"};
  for (std::size_t i = 0; i < commons.size(); ++i)
    EXPECT_EQ(commons[i]->name, names[i]) << i;
  ASSERT_EQ(commons[0]->variables.size(), 2u);
  EXPECT_EQ(commons[0]->variables[1], "Y");
  EXPECT_EQ(commons[2]->variables.at(0), "W");
  const SymbolTable& st = symbols(*mTree);
  EXPECT_TRUE(st.find("V")->get().in_common);
  EXPECT_TRUE(st.is_array("Y"));
}

TEST_F(ParserSpecTest, CommonErrors) {
  EXPECT_EQ(error_of(source({"COMMON /B1/ X", "COMMON /B1/ Y", "END"})), "");
  expect_errors({
    {{"COMMON /B1/ X", "COMMON /B2/ X"},
     "line 2: 'X' is already in a COMMON block"},
    {{"SUBROUTINE S(A)", "COMMON A"},
     "line 2: dummy argument 'A' cannot appear in COMMON"},
    {{"PARAMETER (N = 1)", "COMMON N"},
     "line 2: PARAMETER 'N' cannot appear in COMMON"},
    {{"SUBROUTINE S(N)", "COMMON /B/ A(N)"},
     "line 2: array 'A' in COMMON must have constant bounds"},
    {{"COMMON /B/ C(2,*)"},
     "line 1: assumed-size array 'C' must be a dummy argument"},
    {{"COMMON /B/"},
     "line 1: expected variable name, found end of statement"},
    {{"COMMON /B/ X,"},
     "line 1: expected variable name, found end of statement"},
    {{"COMMON"}, "line 1: expected a COMMON list"},
    {{"SAVE X", "COMMON X"},
     "line 2: saved variable 'X' cannot be in COMMON"},
  });
}

TEST_F(ParserSpecTest, EquivalenceGroups) {
  mTree = parse(source({
    "INTEGER A(10)", "CHARACTER*8 S, T",
    "EQUIVALENCE (A(1), B), (C, D, E(2)), (S(2:3), T)", "REAL E(3)", "END",
  }));
  auto groups = nodes_of<Equivalence>(body(*mTree));
  ASSERT_EQ(groups.size(), 3u);
  EXPECT_EQ(list(groups[0]->items), "A[1] B");
  EXPECT_EQ(list(groups[1]->items), "C D E[2]");
  EXPECT_EQ(list(groups[2]->items), "S{2:3} T");
  expect_errors({
    {{"EQUIVALENCE (A)"},
     "line 1: an EQUIVALENCE group needs at least two items"},
    {{"INTEGER A(10)", "EQUIVALENCE (A(I), B)"},
     "line 2: EQUIVALENCE subscript: 'I' is not a constant"},
    {{"SUBROUTINE S(A)", "EQUIVALENCE (A, B)"},
     "line 2: dummy argument 'A' cannot appear in EQUIVALENCE"},
    {{"PARAMETER (N = 1)", "EQUIVALENCE (N, B)"},
     "line 2: PARAMETER 'N' cannot appear in EQUIVALENCE"},
  });
}

// ============================================================
// EXTERNAL, INTRINSIC, SAVE
// ============================================================

TEST_F(ParserSpecTest, ExternalShadowsIntrinsic) {
  // as intrinsics DBLE(1) is DOUBLE and ABS(I) INTEGER; as external
  // functions they take the implicit type of their names
  EXPECT_EQ(expr_type(parse_expr("DBLE(1)", {"EXTERNAL DBLE"})).type,
            TY::REAL);
  EXPECT_EQ(expr_type(parse_expr("ABS(I)", {"EXTERNAL ABS"})).type,
            TY::REAL);
  mTree = parse(source({"SUBROUTINE S(ABS, I)", "Y = ABS(I)", "END"}));
  auto* assign = dynamic_cast<Assign*>(body(*mTree).stmts.at(0));
  EXPECT_EQ(expr_type(assign->expr).type, TY::REAL);
  mTree = parse(source({"EXTERNAL F, SQRT", "INTRINSIC SIN, DBLE", "END"}));
  const SymbolTable& st = symbols(*mTree);
  EXPECT_TRUE(st.find("SQRT")->get().external);
  EXPECT_TRUE(st.find("DBLE")->get().intrinsic);
  auto ext = nodes_of<External>(body(*mTree));
  ASSERT_EQ(ext.size(), 1u);
  EXPECT_EQ(ext[0]->procedures.size(), 2u);
  EXPECT_EQ(nodes_of<Intrinsic>(body(*mTree)).at(0)->functions.at(1), "DBLE");
}

TEST_F(ParserSpecTest, ExternalIntrinsicErrors) {
  expect_errors({
    {{"INTRINSIC FOO"}, "line 1: 'FOO' is not an intrinsic function"},
    {{"EXTERNAL SIN", "INTRINSIC SIN"},
     "line 2: 'SIN' is already declared EXTERNAL"},
    {{"INTRINSIC SIN", "EXTERNAL SIN"},
     "line 2: 'SIN' is already declared INTRINSIC"},
    {{"EXTERNAL F", "EXTERNAL F"}, "line 2: duplicate EXTERNAL 'F'"},
    {{"INTRINSIC SIN", "INTRINSIC SIN"}, "line 2: duplicate INTRINSIC 'SIN'"},
    {{"EXTERNAL F", "INTEGER F(3)"},
     "line 2: procedure 'F' cannot be an array"},
    {{"EXTERNAL X", "X = 1"}, "line 2: 'X' is a procedure, not a variable"},
  });
}

// gfortran: "Function 'f' requires an argument list", except as a direct
// actual argument.
TEST_F(ParserSpecTest, ProcedureNameNeedsArgumentList) {
  EXPECT_EQ(error_of(source({"EXTERNAL F", "INTRINSIC SIN", "CALL S(F, SIN)",
                             "Y = G(F, 1) + G(1, SIN)", "END"})), "");
  expect_errors({
    {{"EXTERNAL F", "X = F"},
     "line 2: procedure 'F' requires an argument list"},
    {{"INTRINSIC SIN", "X = SIN"},
     "line 2: procedure 'SIN' requires an argument list"},
    {{"EXTERNAL F", "CALL S(F + 1)"},
     "line 2: procedure 'F' requires an argument list"},
    {{"G(X) = X", "Y = G"}, "line 2: procedure 'G' requires an argument list"},
    {{"SF(Y) = Y + 1", "CALL S(SF)"},
     "line 2: statement function 'SF' is not allowed as an actual argument"},
  });
}

TEST_F(ParserSpecTest, SaveStatement) {
  mTree = parse(source({"SAVE", "SAVE X, /B/, Y", "COMMON /B/ Z", "END"}));
  auto saves = nodes_of<Save>(body(*mTree));
  ASSERT_EQ(saves.size(), 2u);
  EXPECT_TRUE(saves[0]->variables.empty());
  EXPECT_TRUE(saves[0]->blocks.empty());
  ASSERT_EQ(saves[1]->variables.size(), 2u);
  EXPECT_EQ(saves[1]->variables[1], "Y");
  ASSERT_EQ(saves[1]->blocks.size(), 1u);
  EXPECT_EQ(saves[1]->blocks[0], "B");
  EXPECT_TRUE(symbols(*mTree).find("X")->get().saved);
  expect_errors({
    {{"SUBROUTINE S(A)", "SAVE A"},
     "line 2: dummy argument 'A' cannot be saved"},
    {{"COMMON /B/ X", "SAVE X"}, "line 2: COMMON variable 'X' cannot be saved"},
    {{"SAVE /B/"},
     "line 1: SAVE of COMMON block /B/ which the unit does not declare"},
    {{"SAVE X,"}, "line 1: expected variable name, found end of statement"},
  });
}

// ============================================================
// DATA
// ============================================================

TEST_F(ParserSpecTest, DataImpliedDo) {
  mTree = parse(source({
    "INTEGER A(3), B(2,2)",
    "DATA (A(I), I = 1, 3) /1, 2, 3/, ((B(I,J), I=1,2), J=1,2) /4*0/",
    "END",
  }));
  auto data = nodes_of<Data>(body(*mTree));
  ASSERT_EQ(data.size(), 2u);
  EXPECT_EQ(list(data[0]->variables), "(A[I],I=1,3)");
  EXPECT_EQ(list(data[0]->values), "1 2 3");
  EXPECT_EQ(list(data[1]->variables), "((B[I,J],I=1,2),J=1,2)");
  EXPECT_EQ(list(data[1]->values), "4*0");
  EXPECT_NE(dynamic_cast<ImpliedDo*>(data[1]->variables[0]), nullptr);
  EXPECT_NE(dynamic_cast<Repeat*>(data[1]->values[0]), nullptr);
}

TEST_F(ParserSpecTest, DataValueForms) {
  mTree = parse(source({
    "PARAMETER (N = 2)", "CHARACTER*4 S, T*8", "DATA X, Y /N*1.0/",
    "DATA Z /-1.0/, C /(1.0, -2.0)/", "DATA S /4HABCD/, T(1:2) /'AB'/",
    "DATA X2, Y2 /1.0, +2.0/ Z2 /N/", "END",
  }));
  auto data = nodes_of<Data>(body(*mTree));
  ASSERT_EQ(data.size(), 7u);
  EXPECT_EQ(list(data[0]->values), "N*1.0");
  EXPECT_EQ(list(data[1]->values), "(neg 1.0)");
  EXPECT_EQ(list(data[2]->values), "(1.0,-2.0)");
  EXPECT_EQ(list(data[3]->values), "4HABCD");
  EXPECT_EQ(list(data[4]->variables), "T{1:2}");
  EXPECT_EQ(list(data[5]->values), "1.0 (pos 2.0)");
  EXPECT_EQ(list(data[6]->values), "N");
}

TEST_F(ParserSpecTest, DataCountsMatch) {
  EXPECT_EQ(error_of(source({
    "PARAMETER (N = 2, M = N + 1)", "INTEGER A(M), B(0:2), C(3)",
    "DATA A /3*1/, B /1, 2*0/", "DATA (C(I), I = 1, 3, 2), X /2*1, 0/",
    "DATA ((C(I), I = 1, J), J = 1, 2) /3*1/", "DATA (Y, I = 1, 2) /2*1.0/",
    "END",
  })), "");
  expect_errors({
    {{"INTEGER A(3)", "DATA A /4*1/"},
     "line 2: DATA statement has more values than variables"},
    {{"INTEGER A(3)", "DATA A /1, 2/"},
     "line 2: DATA statement has more variables than values"},
    {{"INTEGER A(3)", "DATA (A(I), I = 1, 3) /1, 2/"},
     "line 2: DATA statement has more variables than values"},
    {{"DATA X /2*1.0/"},
     "line 1: DATA statement has more values than variables"},
    {{"PARAMETER (N = 0)", "DATA X /N*1.0/"},
     "line 2: DATA statement has more variables than values"},
  });
}

// Implied-DO limits and subscripts use only constants and enclosing
// implied-DO variables; constant subscripts stay inside constant bounds.
TEST_F(ParserSpecTest, DataSubscriptsAndBounds) {
  EXPECT_EQ(error_of(source({
    "REAL A(15), B(0:2, 3)",
    "DATA ((A(I+J*(J-1)/2), I = 1, J), J = 1, 5) /15*1.0/",
    "DATA ((B(I, J), I = 0, 2), J = 1, 3) /9*0.0/, B(2, 3) /1.0/", "END",
  })), "");
  expect_errors({
    {{"INTEGER A(3)", "DATA (A(K), K = I, J) /2*1/"},
     "line 2: implied DO limit: 'I' is not a constant"},
    {{"INTEGER A(3)", "DATA A(I) /1/"},
     "line 2: DATA subscript: 'I' is not a constant"},
    {{"INTEGER A(3)", "DATA A(4) /1/"},
     "line 2: DATA element of 'A' above the array upper bound"},
    {{"INTEGER A(3)", "DATA A(0) /1/"},
     "line 2: DATA element of 'A' below the array lower bound"},
    {{"INTEGER A(3)", "DATA (A(I), I = 1, 4) /4*1/"},
     "line 2: DATA element of 'A' above the array upper bound"},
    {{"SUBROUTINE S(N)", "INTEGER A(N)", "DATA A /3*1/"},
     "line 3: array 'A' with non-constant bounds cannot appear in DATA"},
    {{"INTEGER A(3)", "DATA (A(I), I = 3, 1, 0) /1/"},
     "line 2: implied DO step must not be zero"},
    // the corner trip I = 10 has no inner trips; I = 4 reaches A(4)
    {{"INTEGER A(3)", "DATA ((A(I), J = I, 5), I = 1, 10) /15*0/"},
     "line 2: DATA element of 'A' above the array upper bound"},
    // not monotonic: the subscript is 1 at I = 2 and 3 only
    {{"INTEGER A(2:7)", "DATA (A(I*I-5*I+7), I = 1, 5) /5*0/"},
     "line 2: DATA element of 'A' below the array lower bound"},
    // the full pass spends its budget in L = 1; the corners pass still
    // reaches L = 2
    {{"REAL A(30,30,30,1)",
      "DATA ((((A(I,J,K,L),I=1,30),J=1,30),K=1,30),L=1,2) /54000*0.0/"},
     "line 2: DATA element of 'A' above the array upper bound"},
    {{"REAL A(15)",
      "DATA ((A(I+J*(J-1)/2), I = 1, J), J = 1, 5) /14*1.0/"},
     "line 2: DATA statement has more variables than values"},
  });
}

// Nested implied DOs cost a bounded number of evaluation steps; past the
// budget the checks are left to the interpreter (gfortran takes 0.01 s).
TEST_F(ParserSpecTest, DeeplyNestedDataParsesFast) {
  auto start = std::chrono::steady_clock::now();
  EXPECT_EQ(error_of(
      "      REAL A(10)\n"
      "      DATA ((((A(1),I=1,J),J=1,K),K=1,L),L=1,400) /1.0/\n"
      "      DATA ((((((((((((((A(1),I0=1,2),I1=1,2),I2=1,2),I3=1,2),I4=1\n"
      "     &,2),I5=1,2),I6=1,2),I7=1,2),I8=1,2),I9=1,2),I10=1,2),I11=1,2\n"
      "     &),I12=1,2),I13=1,2) /16384*1.0/\n"
      "      END\n"), "");
  std::chrono::duration<double> elapsed =
      std::chrono::steady_clock::now() - start;
  EXPECT_LT(elapsed.count(), 1.0);
}

// Each PARAMETER is folded once and referenced by its cached value, so a
// chain whose every link uses the previous one several times stays linear.
TEST_F(ParserSpecTest, ParameterChainsParseFast) {
  std::string text = "      PARAMETER (I0 = 1, R0 = 2.0)\n";
  for (int k = 1; k <= 40; ++k) {
    std::string i = "I" + std::to_string(k);
    std::string p = "I" + std::to_string(k - 1);
    std::string r = "R" + std::to_string(k);
    std::string q = "R" + std::to_string(k - 1);
    text += "      PARAMETER (" + i + " = " + p + " + " + p + " - " + p +
            ")\n";
    text += "      PARAMETER (" + r + " = " + q + " / " + q + " * " + q +
            ")\n";
  }
  text += "      CHARACTER*(I40) S\n      END\n";
  auto start = std::chrono::steady_clock::now();
  mTree = parse(text);
  std::chrono::duration<double> elapsed =
      std::chrono::steady_clock::now() - start;
  EXPECT_LT(elapsed.count(), 1.0);
  EXPECT_EQ(symbols(*mTree).type_of("S").size, 1u);
  EXPECT_EQ(symbols(*mTree).find("R40")->get().param->real_value, 2.0);
}

// The corners pass budget is per item: deep items do not starve a later
// one (gfortran: "Data element above array upper bound").
TEST_F(ParserSpecTest, DataCornerBudgetPerItem) {
  std::string sub;
  for (int k = 0; k < 16; ++k)
    sub += (k ? "+I" : "I") + std::to_string(k);
  // 16 nested implied DOs: A(I0+...+I15), I15 innermost
  std::string item = std::string(16, '(') + "A(" + sub + ")";
  for (int k = 15; k >= 0; --k)
    item += ",I" + std::to_string(k) + "=1,2)";
  std::string text = "      REAL A(100)\n      DATA " + item + "," + item +
                     "," + item + ",(A(I),I=1,101) /196709*1.0/\n"
                     "      END\n";
  // the statement is long: no fixed-form column limit here
  mConfig.SCMaxCol = 100000;
  EXPECT_EQ(error_of(text),
            "line 2: DATA element of 'A' above the array upper bound");
}

// gfortran: "Incompatible types in DATA statement"; a Hollerith value
// initializes any type.
TEST_F(ParserSpecTest, DataValueTypes) {
  EXPECT_EQ(error_of(source({
    "LOGICAL L, M", "COMPLEX Z", "CHARACTER*2 C",
    "DATA X /4HABCD/, I /2.5/, Z /1.0/, L /4HABCD/, C /2HAB/",
    "DATA M, J, C /.TRUE., 1, 'AB'/", "END",
  })), "");
  expect_errors({
    {{"DATA L /.FALSE./"},
     "line 1: incompatible types in DATA statement: LOGICAL value for "
     "INTEGER variable"},
    {{"LOGICAL L", "DATA L /1/"},
     "line 2: incompatible types in DATA statement: INTEGER value for "
     "LOGICAL variable"},
    {{"DATA X /'AB'/"},
     "line 1: incompatible types in DATA statement: CHARACTER value for "
     "REAL variable"},
    {{"CHARACTER*2 C", "INTEGER A(2)", "DATA A, C /2*0, 1/"},
     "line 3: incompatible types in DATA statement: INTEGER value for "
     "CHARACTER variable"},
  });
}

TEST_F(ParserSpecTest, DataErrors) {
  expect_errors({
    {{"PARAMETER (N = 2)", "DATA N /3/"},
     "line 2: PARAMETER 'N' cannot appear in DATA"},
    {{"SUBROUTINE S(X)", "DATA X /1.0/"},
     "line 2: dummy argument 'X' cannot appear in DATA"},
    {{"DATA X /Y/"}, "line 1: 'Y' in a DATA value list must be a PARAMETER"},
    {{"DATA F(1) /1/"}, "line 1: 'F' is not an array"},
    {{"DATA X, Y /K*1.0/"}, "line 1: repeat count 'K' must be a PARAMETER"},
    {{"PARAMETER (N = -1)", "DATA X /N*1.0/"},
     "line 2: repeat count must not be negative"},
    {{"INTEGER A(3)", "DATA (A(I), X = 1, 3) /3*1/"},
     "line 2: implied DO variable 'X' must be INTEGER"},
    {{"IMPLICIT NONE", "INTEGER A(3)", "DATA (A(I), I = 1, 3) /3*1/"},
     "line 3: implied DO variable 'I' must be INTEGER"},
    {{"DATA X /-'A'/"}, "line 1: sign before a non-numeric DATA value"},
    {{"DATA X /1.0"}, "line 1: expected '/', found end of statement"},
    {{"DATA X /1.0/,"}, "line 1: unexpected end of statement"},
    {{"PARAMETER (P = 2.0)", "DATA X /-P/"},
     "line 2: sign before a PARAMETER name in a DATA value list"},
  });
}

// BOZ constants (extension, ADR-041): DATA values of INTEGER variables and
// arguments of INT, REAL, DBLE and CMPLX, as gfortran -std=legacy accepts
TEST_F(ParserSpecTest, BozConstants) {
  mTree = parse(source({
    "INTEGER I, J(3), K", "INTEGER*2 I2", "DOUBLE PRECISION D", "COMPLEX C",
    "DATA I /Z'1F'/, (J(N), N = 1, 3) /Z'1', O'2', B'11'/",
    "DATA K, I2 /z\"7fffffff\", Z'7FFF'/",
    "K = INT(Z'1F') + 1", "X = REAL(Z'3F800000')",
    "D = DBLE(Z'3FF0000000000000')", "C = CMPLX(Z'3F800000', Z'40000000')",
    "END",
  }));
  auto data = nodes_of<Data>(body(*mTree));
  ASSERT_EQ(data.size(), 3u);
  EXPECT_EQ(list(data[0]->values), "Z'1F'");
  EXPECT_EQ(list(data[1]->values), "Z'1' O'2' B'11'");
  auto assigns = nodes_of<Assign>(body(*mTree));
  ASSERT_EQ(assigns.size(), 4u);
  EXPECT_EQ(sexpr(assigns[0]->expr), "(+ INT(Z'1F') 1)");
  EXPECT_EQ(expr_type(assigns[1]->expr).type, TY::REAL);
  EXPECT_EQ(expr_type(assigns[2]->expr).type, TY::DOUBLE);
  EXPECT_EQ(expr_type(assigns[3]->expr).type, TY::COMPLEX);
  // folded: INT takes the low 32 bits, REAL the bit pattern (1.0 here)
  EXPECT_EQ(error_of(source({
    "PARAMETER (N = INT(Z'10'), M = INT(Z'1FFFFFFFF'))",
    "PARAMETER (R = REAL(Z'3F800000'))",
    "INTEGER A(N), B(INT(R)), C(-M)", "DATA A /16*0/, B /1*0/, C /1*0/",
    "END",
  })), "");
  expect_errors({
    {{"PARAMETER (N = INT(Z'10'))", "INTEGER A(N)", "DATA A /15*0/"},
     "line 3: DATA statement has more variables than values"},
  });
}

// INT of a BOZ value folds only with the default KIND 4; with KIND 8 the
// value is not cut to the low 32 bits but left unfolded, since INTEGER*8
// results are not typed (ADR-041; gfortran: "DATA statement has
// more variables than values" for the last case)
// lexer-boz-continued: the letter ending one line, or the digits split by
// the line end (gfortran -std=legacy prints 31 for each)
TEST_F(ParserSpecTest, BozContinuedOnTheNextLine) {
  // the value is the joined text, line ends and pad blanks left out
  struct Case { std::string lines; std::string value; };
  const Case cases[] = {
    {"      DATA I /Z\n     $'1F'/\n", "Z'1F'"},
    {"      DATA I /Z'1\n     $F'/\n", "Z'1F'"},
    {"      DATA I /Z\nC comment\n     $  \"1 F\"/\n", "Z\"1 F\""},
    {"      DATA I /Z'1\n     $\n     $F'/\n", "Z'1F'"},
  };
  for (const Case& c : cases) {
    mTree = parse("      INTEGER I\n" + c.lines + "      END\n");
    const auto* prog = dynamic_cast<const Prog*>(mTree->units.at(0));
    ASSERT_NE(prog, nullptr);
    const auto* data = dynamic_cast<const Data*>(prog->body.stmts.back());
    ASSERT_NE(data, nullptr) << c.lines;
    const auto* value = dynamic_cast<const Lit*>(data->values.at(0));
    ASSERT_NE(value, nullptr) << c.lines;
    EXPECT_EQ(value->value, c.value);
    EXPECT_EQ(value->type.type, TY::INTEGER);
  }
  EXPECT_EQ(error_of("      I = INT(Z\n     $'1F') + 1\n      END\n"), "");
  EXPECT_EQ(error_of("      DATA I /Z'1\n     $G'/\n      END\n"),
            "line 1: invalid digit 'G' in BOZ constant Z'1G'");
}

TEST_F(ParserSpecTest, BozIntWithKind) {
  EXPECT_EQ(error_of(source({"INTEGER A(INT(Z'100000002', 4))",
                             "DATA A /2*0/", "END"})), "");
  // other arguments fold whatever the KIND (gfortran accepts these)
  EXPECT_EQ(error_of(source({"PARAMETER (N = INT(3, 8))",
                             "INTEGER A(N), B(INT(3.5, 8))",
                             "DATA A(1) /1/, B /3*0/", "END"})), "");
  EXPECT_EQ(error_of(source({"INTEGER A(INT(Z'100000001', 8) - 1)",
                             "END"})), "");
  // INT(A, KIND) is INTEGER*KIND and a BOZ value folds to KIND bytes
  // (gfortran; before lexer-blank-followups this was rejected as
  // non-constant bounds)
  EXPECT_EQ(error_of(source({"INTEGER A(INT(Z'100000001', 8) - 1)",
                             "DATA A(1) /1/", "END"})), "");
  EXPECT_EQ(error_of(source({"INTEGER A(INT(Z'100000001', 8))",
                             "DATA A /1/", "END"})),
            "line 2: DATA statement has more variables than values");
}

// gfortran -std=legacy: INT(Z'FFFF', 2) is -1, INT(Z'1FF', 1) is -1,
// INT(Z'12345', 2) is 9029, NINT(2.5, 8) is 3, KIND(INT(3, 2)) is 2
TEST_F(ParserSpecTest, IntKindResults) {
  struct Case { const char* expr; std::size_t size; };
  const Case kinds[] = {
    {"INT(3, 8)", 8}, {"INT(Z'3', 2)", 2}, {"NINT(2.5, 1)", 1},
    {"INT(3, 4)", 4}, {"INT(3)", 4}, {"INT(Z'1', 8) + 1", 8},
    {"INT(3, 2) + INT(3, 1)", 2},
  };
  for (const Case& c : kinds) {
    FunType t = expr_type(parse_expr(c.expr));
    EXPECT_EQ(t.type, TY::INTEGER) << c.expr;
    EXPECT_EQ(t.size, c.size) << c.expr;
  }
  // the folded values as bounds: A(9029), B(1), C(3), E(1), F(1)
  EXPECT_EQ(error_of(source({
      "INTEGER*2 I2", "PARAMETER (I2 = INT(Z'12345', 2))",
      "INTEGER A(I2), B(INT(Z'FFFF', 2) + 2), C(NINT(2.5, 8))",
      "INTEGER E(INT(Z'1FF', 1) + 2), F(INT(Z'FFFFFFFFF') + 2)",
      "DATA A(9029), B(1), C(3), E(1), F(1) /5*1/", "END"})), "");
  EXPECT_EQ(error_of(source({
      "INTEGER B(INT(Z'FFFF', 2) + 2)", "DATA B(2) /1/", "END"})),
      "line 2: DATA element of 'B' above the array upper bound");
  EXPECT_EQ(error_of(source({
      "INTEGER*8 J", "PARAMETER (J = INT(3000000000.0D0, 8) * 2)", "END"})),
      "");
  expect_errors({
    {{"PARAMETER (I = INT(70000, 2))"},
     "line 1: constant expression exceeds the range of INTEGER*2"},
    {{"INTEGER*8 J", "PARAMETER (J = INT(1.0E20, 8))"},
     "line 2: constant expression exceeds the range of INTEGER*8"},
    {{"X = INT(3, 3)"}, "line 1: invalid kind 3 for INTEGER in INT"},
    {{"X = NINT(2.5, 0)"}, "line 1: invalid kind 0 for INTEGER in NINT"},
    {{"X = INT(3, -1)"}, "line 1: invalid kind -1 for INTEGER in INT"},
    {{"X = INT(Z'3', 2.0)"},
     "line 1: KIND argument of INT must be INTEGER, not REAL"},
    // gfortran accepts INTEGER*16, unsupported here like its declaration
    {{"X = INT(3, 16)"}, "line 1: unsupported kind INTEGER*16 in INT"},
  });
  // a KIND argument must be a constant (gfortran: "'kind' argument of
  // 'int' intrinsic at (1) must be a constant"; before parser-type-followups
  // it left default INTEGER)
  expect_errors({
    {{"K = 4", "I = INT(3.5, K)"},
     "line 2: KIND argument of INT must be a constant"},
    {{"K = 4", "I = NINT(3.5, K + 1)"},
     "line 2: KIND argument of NINT must be a constant"},
  });
  EXPECT_EQ(expr_type(parse_expr("INT(3, K)", {"PARAMETER (K = 2)"})).size,
            2u);
}

// parser-type-followups, gfortran -std=legacy (checked with KIND()): a
// KIND argument types REAL, AINT, ANINT (REAL*KIND), CMPLX (COMPLEX of
// twice KIND bytes), ICHAR, LEN and INDEX (INTEGER*KIND).
TEST_F(ParserSpecTest, KindArgumentResults) {
  struct Case { const char* expr; TY type; std::size_t size; };
  const Case kinds[] = {
    {"REAL(1, 8)", TY::DOUBLE, 8}, {"REAL(1, 4)", TY::REAL, 4},
    {"REAL(1, 16)", TY::REAL, 16}, {"REAL((1D0, 1D0), 4)", TY::REAL, 4},
    {"REAL(Z'3F800000', 8)", TY::DOUBLE, 8},
    {"CMPLX(1.0, 2.0, 8)", TY::COMPLEX, 16},
    {"CMPLX(1.0, 2.0, 16)", TY::COMPLEX, 32},
    {"CMPLX(1.0, 2.0, 4)", TY::COMPLEX, 8},
    {"AINT(1D0, 4)", TY::REAL, 4}, {"ANINT(1.5, 8)", TY::DOUBLE, 8},
    {"ICHAR('A', 2)", TY::INTEGER, 2}, {"LEN('AB', 1)", TY::INTEGER, 1},
    {"INDEX('A', 'B', .FALSE., 8)", TY::INTEGER, 8},
    {"INDEX('A', 'B', .FALSE.)", TY::INTEGER, 4},
    {"REAL(1)", TY::REAL, 4}, {"CMPLX(1.0, 2.0)", TY::COMPLEX, 8},
  };
  for (const Case& c : kinds) {
    FunType t = expr_type(parse_expr(c.expr, {}, "COMPLEX*32"));
    EXPECT_EQ(t.type, c.type) << c.expr;
    EXPECT_EQ(t.size, c.size) << c.expr;
  }
  expect_errors({
    // gfortran: Invalid kind for REAL at (1)
    {{"X = REAL(1, 3)"}, "line 1: invalid kind 3 for REAL in REAL"},
    {{"X = REAL(1, 10)"}, "line 1: invalid kind 10 for REAL in REAL"},
    {{"X = AINT(1.5, 2)"}, "line 1: invalid kind 2 for REAL in AINT"},
    {{"Z = CMPLX(1.0, 2.0, 3)"},
     "line 1: invalid kind 3 for COMPLEX in CMPLX"},
    {{"I = ICHAR('A', 3)"}, "line 1: invalid kind 3 for INTEGER in ICHAR"},
    {{"X = REAL(1, 2.0)"},
     "line 1: KIND argument of REAL must be INTEGER, not REAL"},
    {{"Z = CMPLX(1.0, 2.0, 2.0)"},
     "line 1: KIND argument of CMPLX must be INTEGER, not REAL"},
    {{"K = 4", "X = REAL(1, K)"},
     "line 2: KIND argument of REAL must be a constant"},
    {{"K = 8", "Z = CMPLX(1.0, 2.0, K)"},
     "line 2: KIND argument of CMPLX must be a constant"},
  });
}

// gfortran -std=legacy argument counts: "Too many arguments in call to
// 'ifix'" (the specific names take no KIND), "Missing actual argument 'p'
// in call to 'mod'", "Intrinsic 'max' at (1) must have at least two
// arguments".
TEST_F(ParserSpecTest, IntrinsicArgumentCounts) {
  expect_errors({
    {{"I = IFIX(2.0, 8)"}, "line 1: too many arguments in call to 'IFIX'"},
    {{"I = IDINT(2.0D0, 8)"},
     "line 1: too many arguments in call to 'IDINT'"},
    {{"X = FLOAT(2, 8)"}, "line 1: too many arguments in call to 'FLOAT'"},
    {{"X = SNGL(2.0D0, 8)"}, "line 1: too many arguments in call to 'SNGL'"},
    {{"X = DBLE(1.0, 8)"}, "line 1: too many arguments in call to 'DBLE'"},
    {{"X = DINT(1D0, 8)"}, "line 1: too many arguments in call to 'DINT'"},
    {{"X = ABS(1.0, 8)"}, "line 1: too many arguments in call to 'ABS'"},
    {{"X = SQRT(1.0, 2.0)"}, "line 1: too many arguments in call to 'SQRT'"},
    {{"I = INT(1.5, 8, 2)"}, "line 1: too many arguments in call to 'INT'"},
    {{"Z = CMPLX(1.0, 2.0, 8, 1)"},
     "line 1: too many arguments in call to 'CMPLX'"},
    {{"I = INDEX('A', 'B', .TRUE., 8, 1)"},
     "line 1: too many arguments in call to 'INDEX'"},
    {{"L = LGE('A', 'B', 1)"}, "line 1: too many arguments in call to 'LGE'"},
    {{"I = INT()"}, "line 1: missing actual argument in call to 'INT'"},
    {{"X = MOD(1.0)"}, "line 1: missing actual argument in call to 'MOD'"},
    {{"X = SIN()"}, "line 1: missing actual argument in call to 'SIN'"},
    {{"I = MAX(1)"},
     "line 1: intrinsic 'MAX' must have at least two arguments"},
    {{"X = AMAX0(1)"},
     "line 1: intrinsic 'AMAX0' must have at least two arguments"},
  });
  EXPECT_EQ(error_of(source({
                "CHARACTER C",
                "X = ATAN(1.0, 2.0) + MAX(1.0, 2.0, 3.0, 4.0) + AINT(1.5, 8)",
                "I = MIN0(1, 2, 3) + INDEX('A', 'B') + LEN('A', 8)",
                "C = CHAR(65, 1)", "END"})),
            "");
}

// gfortran -std=legacy takes a Hollerith PARAMETER value for any type, its
// characters the value's bytes (little endian, blank padded): PARAMETER (I
// = 2HAB) is 538985025, INTEGER*2 K = 1HA 8257, REAL X = 4HABCD 781.035217
// (before parser-type-followups: cannot have a CHARACTER value).
TEST_F(ParserSpecTest, HollerithParameterValues) {
  mTree = parse(source({
    "INTEGER*2 K", "LOGICAL L", "CHARACTER*2 C", "DOUBLE PRECISION D",
    "PARAMETER (I = 2HAB, J = 6HABCDEF, K = 1HA, X = 4HABCD, L = (1HA))",
    "PARAMETER (C = 2HAB, D = 8HABCDEFGH)", "END",
  }));
  auto params = nodes_of<Param>(body(*mTree));
  ASSERT_EQ(params.size(), 7u);
  EXPECT_EQ(params[0]->int_value, 538985025);
  EXPECT_EQ(params[1]->int_value, 1145258561);
  EXPECT_EQ(params[2]->int_value, 8257);
  ASSERT_TRUE(params[3]->real_value.has_value());
  EXPECT_FLOAT_EQ(static_cast<float>(*params[3]->real_value), 781.035217f);
  EXPECT_EQ(params[3]->type.type, TY::REAL);
  EXPECT_EQ(params[4]->type.type, TY::LOGICAL);
  EXPECT_EQ(params[5]->type.type, TY::CHARACTER);
  ASSERT_TRUE(params[6]->real_value.has_value());
  // the folded value bounds arrays
  EXPECT_EQ(error_of(source({"INTEGER*2 K", "PARAMETER (K = 1HA)",
                             "INTEGER A(K)", "DATA A(8257) /1/", "END"})),
            "");
  EXPECT_EQ(error_of(source({"INTEGER*2 K", "PARAMETER (K = 1HA)",
                             "INTEGER A(K)", "DATA A(8258) /1/", "END"})),
            "line 4: DATA element of 'A' above the array upper bound");
}

TEST_F(ParserSpecTest, BozConstantErrors) {
  const char* only = "BOZ constant Z'1F' is allowed only as a DATA value or "
                     "an argument of INT, REAL, DBLE or CMPLX";
  auto at = [&](int line) {
    return "line " + std::to_string(line) + ": " + only;
  };
  struct Case {
    std::vector<std::string> lines;
    std::string error;
  };
  std::vector<Case> cases = {
    {{"PARAMETER (I = Z'1F')"}, at(1)},
    {{"I = Z'1F'"}, at(1)},
    {{"I = Z'1F' + 1"}, at(1)},
    {{"IF (I .EQ. Z'1F') STOP"}, at(1)},
    {{"PRINT *, Z'1F'"}, at(1)},
    {{"CALL S(Z'1F')"}, at(1)},
    {{"I = F(Z'1F')"}, at(1)},
    {{"X = FLOAT(Z'1F')"}, at(1)},
    {{"I = INT(-Z'1F')"}, at(1)},
    {{"I = INT((Z'1F'))"}, at(1)},
    {{"EXTERNAL INT", "I = INT(Z'1F')"}, at(2)},
  };
  // never a KIND argument (gfortran: Invalid KIND parameter of INT, 'kind'
  // argument of 'real' intrinsic must be INTEGER)
  auto kind = [&](const char* boz) {
    return "line 1: BOZ constant " + std::string(boz) + " is allowed only as "
           "a DATA value or an argument of INT, REAL, DBLE or CMPLX";
  };
  cases.push_back({{"I = INT(Z'1', Z'2')"}, kind("Z'2'")});
  cases.push_back({{"X = REAL(Z'1', Z'4')"}, kind("Z'4'")});
  cases.push_back({{"I = INT(1.5, Z'4')"}, kind("Z'4'")});
  cases.push_back({{"C = CMPLX(1.0, 2.0, Z'4')"}, kind("Z'4'")});
  for (const Case& c : cases) {
    std::string text;
    for (const std::string& line : c.lines) text += source({line});
    EXPECT_EQ(error_of(text + source({"END"})), c.error) << text;
  }
  // a KIND argument after a BOZ value (gfortran accepts)
  EXPECT_EQ(error_of(source({
    "DOUBLE PRECISION D", "COMPLEX C",
    "PARAMETER (D = REAL(Z'3FF0000000000000', 8))",
    "X = REAL(Z'3F800000', 4)", "C = CMPLX(Z'3F800000', Z'40000000', 4)",
    "END",
  })), "");
  expect_errors({
    {{"REAL X", "DATA X /Z'3F800000'/"},
     "line 2: incompatible types in DATA statement: BOZ value for REAL "
     "variable"},
    {{"DATA X /Z'1'/"},
     "line 1: incompatible types in DATA statement: BOZ value for REAL "
     "variable"},
    {{"DOUBLE PRECISION D", "DATA D /Z'1'/"},
     "line 2: incompatible types in DATA statement: BOZ value for DOUBLE "
     "PRECISION variable"},
    {{"CHARACTER*4 C", "DATA C /Z'41424344'/"},
     "line 2: incompatible types in DATA statement: BOZ value for "
     "CHARACTER variable"},
    {{"LOGICAL L", "DATA L /Z'1'/"},
     "line 2: incompatible types in DATA statement: BOZ value for LOGICAL "
     "variable"},
    {{"DATA I /-Z'1F'/"},
     "line 1: sign before a BOZ constant in a DATA value list"},
  });
}

// ============================================================
// Statement functions
// ============================================================

TEST_F(ParserSpecTest, StatementFunctionDummiesShadowUnitNames) {
  mTree = parse(source({
    "INTEGER K", "PARAMETER (N = 2)", "F(K, Y) = K + Y",
    "H(SIN) = SIN * 2.0", "Q(N) = N + 1", "G(X) = X", "P(X) = G(X) * 2",
    "END",
  }));
  auto funcs = nodes_of<StmtFunc>(body(*mTree));
  ASSERT_EQ(funcs.size(), 5u);
  // K keeps the unit's INTEGER type, Y is implicitly REAL
  EXPECT_EQ(expr_type(funcs[0]->expr).type, TY::REAL);
  // SIN is a REAL scalar inside H, not the intrinsic
  EXPECT_EQ(sexpr(funcs[1]->expr), "(* SIN 2.0)");
  // the dummy N shadows the PARAMETER
  EXPECT_EQ(sexpr(funcs[2]->expr), "(+ N 1)");
  EXPECT_EQ(sexpr(funcs[4]->expr), "(* G(X) 2)");
  EXPECT_EQ(expr_type(funcs[4]->expr).type, TY::REAL);
}

TEST_F(ParserSpecTest, StatementFunctionErrors) {
  expect_errors({
    {{"F(X, X) = X"}, "line 1: duplicate dummy argument 'X'"},
    {{"F(X) = X + F(X)"}, "line 1: statement function 'F' references itself"},
    {{"INTEGER A(3)", "F(A) = A + 1"},
     "line 2: statement function dummy argument 'A' must not be an array "
     "or statement function name"},
    {{"G(X) = X", "F(G) = G + 1.0"},
     "line 2: statement function dummy argument 'G' must not be an array "
     "or statement function name"},
    {{"SUBROUTINE S(A, A)"}, "line 1: duplicate dummy argument 'A'"},
  });
}

// ============================================================
// Intrinsic result types
// ============================================================

// KIND() of each reference under gfortran -std=legacy.
TEST_F(ParserSpecTest, GenericIntrinsicResultTypes) {
  struct Case { const char* expr; TY type; std::size_t size; };
  const std::initializer_list<std::string> decls = {
    "INTEGER*2 I2", "INTEGER*8 I8", "INTEGER I", "REAL R",
    "DOUBLE PRECISION D", "REAL*16 Q", "COMPLEX C", "COMPLEX*16 Z16",
    "CHARACTER*4 S",
  };
  const Case cases[] = {
    {"ABS(I2)", TY::INTEGER, 2},     {"ABS(Z16)", TY::DOUBLE, 8},
    {"ABS(C)", TY::REAL, 4},         {"MOD(I2, I2)", TY::INTEGER, 2},
    {"MOD(I2, I8)", TY::INTEGER, 8}, {"MAX(I2, I8)", TY::INTEGER, 8},
    {"MIN(R, D)", TY::DOUBLE, 8},    {"SQRT(Q)", TY::REAL, 16},
    {"SQRT(Z16)", TY::COMPLEX, 16},  {"ATAN2(Q, Q)", TY::REAL, 16},
    {"REAL(Z16)", TY::DOUBLE, 8},    {"AIMAG(Z16)", TY::DOUBLE, 8},
    {"CMPLX(Q, Q)", TY::COMPLEX, 8}, {"SIGN(I2, I2)", TY::INTEGER, 2},
    {"INT(Q)", TY::INTEGER, 4},      {"NINT(Q)", TY::INTEGER, 4},
    {"AINT(Q)", TY::REAL, 16},       {"DIM(I2, I2)", TY::INTEGER, 2},
    {"CONJG(Z16)", TY::COMPLEX, 16}, {"DBLE(Z16)", TY::DOUBLE, 8},
    {"ANINT(Q)", TY::REAL, 16},      {"LOG10(Q)", TY::REAL, 16},
    {"DPROD(R, R)", TY::DOUBLE, 8},  {"TAN(Z16)", TY::COMPLEX, 16},
    {"DCMPLX(R, R)", TY::COMPLEX, 16}, {"DIMAG(Z16)", TY::DOUBLE, 8},
    {"REAL(I)", TY::REAL, 4},        {"EXP(D)", TY::DOUBLE, 8},
    {"LEN(S)", TY::INTEGER, 4},      {"IABS(I2)", TY::INTEGER, 4},
    {"sqrt(r)", TY::REAL, 4},
    // gfortran rejects these argument types; the parser leaves the error to
    // the interpreter
    {"SQRT(I)", TY::UNKNOWN, 0},     {"LOG10(C)", TY::UNKNOWN, 0},
  };
  for (const Case& c : cases) {
    FunType t = expr_type(parse_expr(c.expr, decls));
    EXPECT_EQ(t.type, c.type) << c.expr;
    EXPECT_EQ(t.size, c.size) << c.expr;
  }
}

TEST_F(ParserSpecTest, MixedTypeIntrinsicArgumentsThrow) {
  expect_errors({
    {{"X = MAX(1, 2.0)"}, "line 1: arguments of MAX must have the same type"},
    {{"X = MOD(I, R)"}, "line 1: arguments of MOD must have the same type"},
  });
}

// ============================================================
// Symbol table and printer
// ============================================================

TEST_F(ParserSpecTest, SymbolStaysSmall) {
  EXPECT_LE(sizeof(Symbol), 40u);
}

TEST_F(ParserSpecTest, DebugPrinterShowsSpecificationNodes) {
  mTree = parse(source({
    "IMPLICIT NONE", "INTEGER A(0:2), N, I", "PARAMETER (N = 3)",
    "DATA (A(I), I = 0, 2) /N*1/", "SAVE A", "END",
  }));
  std::string text = printed();
  EXPECT_NE(text.find("Implicit { NONE }"), std::string::npos);
  EXPECT_NE(text.find("Param { name=\"N\", type=INTEGER }"),
            std::string::npos);
  EXPECT_NE(text.find("Bound\n"), std::string::npos);
  EXPECT_NE(text.find("lower:\n"), std::string::npos);
  EXPECT_NE(text.find("ImpliedDo\n"), std::string::npos);
  EXPECT_NE(text.find("Repeat\n"), std::string::npos);
  EXPECT_NE(text.find("Save { variables=[A], blocks=[] }"),
            std::string::npos);
}

} // namespace f77i
