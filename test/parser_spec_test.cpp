#include <cmath>
#include <cstddef>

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
  });
}

// A dummy's or an automatic object's CHARACTER*(expr) length may use
// dummies and COMMON variables (gfortran -std=legacy); the Decl keeps the
// expression and the type is CHARACTER*(*) to the static checks.
TEST_F(ParserSpecTest, NonConstantCharacterLengths) {
  mTree = parse(source({
    "SUBROUTINE S(C, N, A, D)", "INTEGER A(N)", "COMMON /B/ M",
    "CHARACTER*(N+1) C, T", "CHARACTER U*(M), V*(A(1)), D*(*), W*(LEN(D))",
    "CHARACTER*(N) X", "INTEGER N", "T = C // U", "END",
  }));
  std::vector<const Decl*> decls = nodes_of<Decl>(body(*mTree));
  std::string lengths;
  for (const Decl* d : decls)
    if (d->type.type == TY::CHARACTER)
      lengths += std::string(d->name) + "=" + sexpr(d->length) + " ";
  EXPECT_EQ(lengths, "C=(+ N 1) T=(+ N 1) U=M V=A[1] D=_ W=LEN(D) X=N ");
  EXPECT_TRUE(symbols(*mTree).type_of("T").varlen);
  // each entity owns its own copy of a shared length
  EXPECT_NE(decls[1]->length, decls[2]->length);
  EXPECT_NE(printed().find("length:\n"), std::string::npos);
  // gfortran's extension intrinsics may appear in such a length too
  EXPECT_EQ(error_of(source({
    "SUBROUTINE S2(B, N)", "CHARACTER*(*) B", "CHARACTER*(LEN_TRIM(B)) A",
    "CHARACTER*(IAND(N, 7)) C", "END",
  })), "");
  expect_errors({
    {{"CHARACTER*(N) T"},
     "line 1: CHARACTER length must be a constant INTEGER expression"},
    {{"SUBROUTINE S(N, X)", "REAL X", "CHARACTER*(X) T"},
     "line 3: CHARACTER length must be INTEGER, not REAL"},
    // gfortran: "Specification function 'nf' must be PURE"
    {{"SUBROUTINE S(N)", "CHARACTER*(NF(N)) T"},
     "line 2: CHARACTER length: 'NF' is not an intrinsic function"},
    {{"SUBROUTINE S(N)", "CHARACTER*(K) T"},
     "line 2: 'K' in a CHARACTER length must be a constant, dummy argument "
     "or COMMON variable"},
    {{"SUBROUTINE S(N)", "CHARACTER*(N) T", "SAVE T"},
     "line 2: automatic object 'T' with a non-constant length cannot have "
     "the SAVE attribute"},
    {{"SUBROUTINE S(N)", "CHARACTER*(N) T", "DATA T /'A'/"},
     "line 2: automatic object 'T' with a non-constant length cannot be in "
     "DATA"},
    {{"SUBROUTINE S(N)", "CHARACTER*(N) T", "COMMON /B/ T"},
     "line 2: automatic object 'T' with a non-constant length cannot be in "
     "COMMON"},
    {{"SUBROUTINE S(N)", "CHARACTER*(N) T", "EQUIVALENCE (T, U)"},
     "line 2: automatic object 'T' with a non-constant length cannot be in "
     "EQUIVALENCE"},
  });
}

// Constant arithmetic is checked against the INTEGER kind's range instead
// of overflowing (gfortran: "exceeds the range of INTEGER(4)").
TEST_F(ParserSpecTest, ConstantOverflowThrows) {
  expect_errors({
    {{"CHARACTER*(10**30) S"},
     "line 1: constant expression exceeds the range of INTEGER*4"},
    {{"PARAMETER (N = 2**31)"},
     "line 1: constant expression exceeds the range of INTEGER*4"},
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

// An external function may be declared CHARACTER*(*) in a caller and
// passed on, but only a dummy one may be referenced (gfortran -std=legacy:
// "Function 'f' is declared CHARACTER(*) and cannot be used at (1) since it
// is not a dummy argument").
TEST_F(ParserSpecTest, AssumedLengthExternalFunction) {
  EXPECT_EQ(error_of(source({"CHARACTER*(*) F", "EXTERNAL F", "CALL G(F)",
                             "END", "SUBROUTINE S(H)", "CHARACTER*(*) H",
                             "EXTERNAL H", "PRINT *, H(1)", "END"})),
            "");
  expect_errors({
    {{"CHARACTER*(*) F", "EXTERNAL F", "PRINT *, F(1)"},
     "line 3: function 'F' is declared CHARACTER*(*) and "
     "cannot be referenced since it is not a dummy argument"},
    {{"SUBROUTINE S(N)", "CHARACTER*(*) F", "PRINT *, F(N)"},
     "line 2: 'F' of length (*) must be a dummy argument, PARAMETER or a "
     "function result"},
    {{"CHARACTER*(*) F", "EXTERNAL F", "CHARACTER*4 C", "C = F(1) // 'X'"},
     "line 4: function 'F' is declared CHARACTER*(*) and "
     "cannot be referenced since it is not a dummy argument"},
    {{"IMPLICIT CHARACTER*(*) (F)", "PRINT *, F(1)"},
     "line 2: function 'F' is declared CHARACTER*(*) and "
     "cannot be referenced since it is not a dummy argument"},
    // not referenced, not EXTERNAL: no function
    {{"CHARACTER*(*) F", "X = 1"},
     "line 1: 'F' of length (*) must be a dummy argument, PARAMETER or a "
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
    {{"INTEGER A(3)", "PARAMETER (A = [1, 2])"},
     "line 2: PARAMETER 'A' has the shape (3), its value (2)"},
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
  // 4 triangular levels up to 25 n (n**4 steps), 14 levels of 2048 n steps
  expect_linear_parse([](int n) {
    return "      REAL A(10)\n"
           "      DATA ((((A(1),I=1,J),J=1,K),K=1,L),L=1," +
           std::to_string(25 * n) + ") /1.0/\n"
           "      DATA ((((((((((((((A(1),I0=1,2),I1=1,2),I2=1,2),I3=1,2),\n"
           "     &I4=1,2),I5=1,2),I6=1,2),I7=1,2),I8=1,2),I9=1,2),I10=1,2)\n"
           "     &,I11=1," + std::to_string(n) + "),I12=1,2),I13=1,2) /" +
           std::to_string(8192 * n) + "*1.0/\n      END\n";
  }, 4);
}

// Each PARAMETER is folded once and referenced by its cached value, so a
// chain whose every link uses the previous one several times stays linear.
TEST_F(ParserSpecTest, ParameterChainsParseFast) {
  expect_linear_parse([](int n) {
    std::string text = "      PARAMETER (I0 = 1, R0 = 2.0)\n";
    for (int k = 1; k <= n; ++k) {
      std::string i = "I" + std::to_string(k);
      std::string p = "I" + std::to_string(k - 1);
      std::string r = "R" + std::to_string(k);
      std::string q = "R" + std::to_string(k - 1);
      text += "      PARAMETER (" + i + " = " + p + " + " + p + " - " + p +
              ")\n";
      text += "      PARAMETER (" + r + " = " + q + " / " + q + " * " + q +
              ")\n";
    }
    return text + "      CHARACTER*(I" + std::to_string(n) +
           ") S\n      END\n";
  }, 10);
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

// interp-const-followups: TRANSFER of INTEGER constants is folded, so a KIND
// from it types and checks the reference like a literal one, also in
// declarations that nothing uses. The value for a KIND not folded here
// (EXPONENT) is not checked against INTEGER*4.
TEST_F(ParserSpecTest, TransferAsKindArgument) {
  static const struct {
    const char* expr;
    std::size_t size;
  } SIZES[] = {
    {"INT(3000000000_8, TRANSFER(8, 1))", 8},
    {"INT(-128, TRANSFER(1, 1))", 1},
    {"INT(INT(300, TRANSFER(2, 1)), TRANSFER(8_8, 1))", 8},
    {"INT(3, KIND=TRANSFER(2, 1_2))", 2},
    {"NINT(2.5, TRANSFER(2, 1)) * INT(3, TRANSFER(1, 1))", 2},
    {"ICHAR('A', TRANSFER(1, 1))", 1},
    {"LEN('AB', TRANSFER(8, 1))", 8},
    {"INDEX('AB', 'B', KIND=TRANSFER(2, 1))", 2},
    {"REAL(1, TRANSFER(8, 1)) / 3", 8},
    {"CMPLX(1.0, 2.0, TRANSFER(8, 1))", 16},
  };
  for (const auto& c : SIZES)
    EXPECT_EQ(expr_type(parse_expr(c.expr)).size, c.size) << c.expr;
  EXPECT_EQ(expr_type(parse_expr("LOGICAL(.TRUE., TRANSFER(1, 1))", {},
                                 "LOGICAL")).size, 1u);
  static const struct {
    const char* value;
    long long n;
  } VALUES[] = {
    {"INT(3000000000_8, TRANSFER(8, 1))", 3000000000},
    {"INT(3000000000_8, EXPONENT(128.0))", 3000000000},
    {"INT(3, TRANSFER(8, 1))**30", 205891132094649},
    {"ABS(INT(-3000000000_8, EXPONENT(128.0)))", 3000000000},
    {"INT(100, TRANSFER(1, 1)) * 2", 200},
    {"INT(Z'FF', TRANSFER(1, 1))", -1},
    {"TRANSFER(300, 1_1)", 44},
    {"TRANSFER(-1_8, 1)", -1},
  };
  for (const auto& c : VALUES) {
    mTree = parse(source({
        "INTEGER*8 L", std::string("PARAMETER (L = ") + c.value + ")", "END"}));
    EXPECT_EQ(symbols(*mTree).find("L")->get().param->int_value, c.n)
        << c.value;
  }
  expect_errors({
    {{"PARAMETER (K = INT(300, TRANSFER(1, 1)))"},
     "line 1: constant expression exceeds the range of INTEGER*1"},
    {{"X = 1", "K = INT(-129, TRANSFER(1, 1))"},
     "line 2: constant expression exceeds the range of INTEGER*1"},
    {{"K = INT(INT(300, TRANSFER(2, 1)), 1)"},
     "line 1: constant expression exceeds the range of INTEGER*1"},
    {{"PRINT *, INT(100, TRANSFER(1, 1)) + INT(100, TRANSFER(1, 1))"},
     "line 1: constant expression exceeds the range of INTEGER*1"},
    {{"X = REAL(1D300, TRANSFER(4, 1))"},
     "line 1: constant expression exceeds the range of REAL"},
    {{"INTEGER B", "INTEGER A(INT(5, TRANSFER(3, 1)))"},
     "line 2: invalid kind 3 for INTEGER in INT"},
    {{"X = REAL(1, TRANSFER(5, 1))"},
     "line 1: invalid kind 5 for REAL in REAL"},
    {{"CHARACTER*(INT(300, TRANSFER(1, 1))) C"},
     "line 1: constant expression exceeds the range of INTEGER*1"},
    {{"K = 8", "I = INT(7, TRANSFER(K, 1))"},
     "line 2: KIND argument of INT: 'K' is not a constant"},
    // no guess where the value depends on a KIND not folded here
    {{"CHARACTER*(ISHFT(INT(100, EXPONENT(8.0)), 1)) C"},
     "line 1: CHARACTER length must be a constant INTEGER expression"},
    {{"CHARACTER*(INT(Z'FF', EXPONENT(8.0))) C"},
     "line 1: CHARACTER length must be a constant INTEGER expression"},
    {{"CHARACTER*(IBSET(INT(0, EXPONENT(8.0)), 70)) C"},
     "line 1: bit position or count of IBSET is out of range"},
  });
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

// The types of the GNU_INTRINSICS table (gfortran -std=legacy): fixed, the
// first or last argument's, all arguments' or left UNKNOWN (array-valued or
// polymorphic).
TEST_F(ParserSpecTest, ExtensionFunctionTypes) {
  struct Case { const char* expr; TY type; std::size_t size; };
  const Case cases[] = {
    {"ACHAR(65)", TY::CHARACTER, 1},
    {"ADJUSTL(C)", TY::CHARACTER, 5},
    {"IAND(I, 3)", TY::INTEGER, 4},
    {"ISHFT(J, 2)", TY::INTEGER, 8},
    {"SCAN(C, 'A')", TY::INTEGER, 4},
    {"LEN_TRIM(C)", TY::INTEGER, 4},
    {"BTEST(I, 2)", TY::LOGICAL, 4},
    {"DERF(D)", TY::DOUBLE, 8},
    {"ERF(Y)", TY::REAL, 4},
    {"ERF(D)", TY::DOUBLE, 8},
    {"ZABS((1D0, 2D0))", TY::DOUBLE, 8},
    {"CDSQRT((1D0, 2D0))", TY::COMPLEX, 16},
    {"HUGE(D)", TY::DOUBLE, 8},
    {"KIND(1D0)", TY::INTEGER, 4},
    {"MERGE(D, 1D0, .TRUE.)", TY::DOUBLE, 8},
    {"CEILING(X)", TY::INTEGER, 4},
    {"SECOND()", TY::REAL, 4},
    {"TRANSFER(I, X)", TY::UNKNOWN, 0},
  };
  const std::initializer_list<std::string> decls = {
    "CHARACTER*5 C", "INTEGER*8 J", "DOUBLE PRECISION D",
  };
  for (const Case& c : cases) {
    FunType type = expr_type(parse_expr(
        c.expr, decls, c.type == TY::CHARACTER ? "CHARACTER*9"
                       : c.type == TY::LOGICAL ? "LOGICAL"
                                               : "DOUBLE PRECISION"));
    EXPECT_EQ(type.type, c.type) << c.expr;
    if (c.type != TY::UNKNOWN) EXPECT_EQ(type.size, c.size) << c.expr;
  }
  EXPECT_TRUE(expr_type(parse_expr("TRIM(C)", decls, "CHARACTER*9")).varlen);
  // a declared type leaves the name the intrinsic (see
  // DeclaredTypeOfIntrinsic for its result), the user's own procedure or
  // array of the name does not
  expect_errors({
    {{"INTEGER TRIM", "CHARACTER*4 C", "C = TRIM(C) // 'A'"}, ""},
    {{"INTEGER IAND", "EXTERNAL IAND", "I = IAND(1, 2, 3) + 1"}, ""},
    {{"DIMENSION ACHAR(3)", "X = ACHAR(1) + 1"}, ""},
    {{"TRIM(X) = X + 1", "Y = TRIM(1.0) + 1"}, ""},
    {{"SUBROUTINE S(TRIM)", "Y = TRIM(1.0) + 1"}, ""},
    {{"PRINT *, IAND(1, 2)", "END", "SUBROUTINE IAND(I)"}, ""},
  });
}

// REAL*8 RAND: gfortran gives the first reference of some intrinsics the
// declared type, later ones their own. Such a reference is UNKNOWN here,
// which fits every check in any order; an IMPLICIT type changes nothing.
TEST_F(ParserSpecTest, DeclaredTypeOfIntrinsic) {
  expect_errors({
    // the first reference
    {{"REAL*8 RAND, Y", "Y = DSQRT(RAND(0))"}, ""},
    {{"IMPLICIT REAL*8 (A-H, O-Z)", "REAL*8 RAN",
      "Z = DSQRT(-2.D0 * DLOG(RAN(ISEED)))"}, ""},
    {{"REAL*8 X, RAN", "X = DLOG(RAN(3))", "END", "REAL*8 FUNCTION RAN(I)",
      "RAN = I"}, ""},
    {{"REAL*8 ETIME, D", "DIMENSION T(2)", "D = DSQRT(ETIME(T))"}, ""},
    {{"INTEGER ISNAN", "IF (ISNAN(X) .NE. 0) STOP"}, ""},
    // later ones, and all with an INTRINSIC statement
    {{"REAL*8 AMAX1, D", "D = AMAX1(X, 1.0)", "Y = ALOG(AMAX1(X, 1.0))"}, ""},
    {{"REAL MAX0", "X = MAX0(I, J)", "DO 1 K = 1, MOD(MAX0(I, J), 3)",
      "    1 CONTINUE"}, ""},
    {{"REAL*8 AMAX1", "INTRINSIC AMAX1", "Z = ALOG(AMAX1(X, 1.0))"}, ""},
    {{"INTEGER AMAX1", "I = IABS(AMAX1(AMAX1(1.0, X), 3.0))"}, ""},
    {{"REAL*8 SNGL, D", "Y = ALOG(SNGL(EPSILON(D)))"}, ""},
    // every other place that checks a type
    {{"INTEGER ISNAN", "I = ISNAN(X)", "IF (ISNAN(X)) STOP"}, ""},
    {{"REAL MAX0", "CHARACTER*9 C", "DIMENSION A(9)", "X = MAX0(I, J)",
      "A(MAX0(I, J)) = 1", "PRINT *, C(MAX0(I, J):)",
      "OPEN (MAX0(I, J), RECL=MAX0(I, J))", "WRITE (MAX0(I, J), *) X"}, ""},
    // INTEGER CHAR: gfortran accepts 1.0 + CHAR(I) as the first reference
    // and CHAR(I) // 'A', UNKNOWN fits both
    {{"INTEGER CHAR, TRIM", "CHARACTER C", "X = 1.0 + CHAR(I) + CHAR(65)",
      "C = CHAR(I) // TRIM(C)", "X = 1.0 + TRIM(C)"}, ""},
    // constant references have the intrinsic's type
    {{"REAL MAX0", "PARAMETER (N = MAX0(1, 2), K = KIND(MAX0(1, 2)))",
      "DIMENSION A(MAX0(N, K))", "I = MOD(MAX0(1, 2), 3)"}, ""},
    // nothing changes without a type of its own
    {{"IMPLICIT REAL*8 (A-H, O-Z)", "Y = DSQRT(RAND(1))"},
     "line 2: argument of DSQRT must be DOUBLE PRECISION, not REAL"},
    {{"REAL RAND", "Y = DSQRT(RAND(1))"},
     "line 2: argument of DSQRT must be DOUBLE PRECISION, not REAL"},
    {{"REAL*8 SECOND, D", "D = DSQRT(SECOND())"},
     "line 2: argument of DSQRT must be DOUBLE PRECISION, not REAL"},
    {{"CHARACTER*7 CHAR", "X = 1.0 + CHAR(I)"},
     "line 2: operands of operator '+' are REAL/CHARACTER*1"},
  });
}

// gfortran: "Missing actual argument 'set' in call to 'scan'", "Too many
// arguments in call to 'iand'".
TEST_F(ParserSpecTest, ExtensionFunctionArgumentCounts) {
  expect_errors({
    {{"I = SCAN('A', KIND=4)"},
     "line 1: missing actual argument in call to 'SCAN'"},
    {{"I = IAND(1)"}, "line 1: missing actual argument in call to 'IAND'"},
    {{"I = COUNT()"}, "line 1: missing actual argument in call to 'COUNT'"},
    {{"I = IAND(1, 2, 3)"},
     "line 1: too many arguments in call to 'IAND'"},
    {{"I = IARGC(1)"}, "line 1: too many arguments in call to 'IARGC'"},
    {{"I = SCAN('A', 'B', KIND=4) + IARGC()"}, ""},
  });
}

// KIND and LEN depend on their argument's type only: constants wherever one
// is needed (gfortran).
TEST_F(ParserSpecTest, KindAndLenOfTypedArguments) {
  mTree = parse(source({
    "DOUBLE PRECISION D", "CHARACTER*5 C", "INTEGER*2 I2", "COMPLEX*16 Z",
    "PARAMETER (K1 = KIND(1D0), K2 = KIND(D), K3 = KIND(I2))",
    "PARAMETER (K4 = KIND(Z), K5 = KIND('AB'), K6 = KIND(.TRUE.))",
    "PARAMETER (K7 = KIND(1 + X), L1 = LEN(C))",
    "PARAMETER (L2 = LEN(C, KIND=4), L3 = LEN(C, 4))",
    "REAL A(KIND(1D0))", "CHARACTER*(KIND(1D0)) S", "DATA A(KIND(D)) /1./",
    "X = REAL(1, KIND=KIND(1D0)) + REAL(1, KIND(D))", "END",
  }));
  const std::pair<const char*, long long> values[] = {
    {"K1", 8}, {"K2", 8}, {"K3", 2}, {"K4", 8}, {"K5", 1}, {"K6", 4},
    {"K7", 4}, {"L1", 5}, {"L2", 5}, {"L3", 5},
  };
  for (const auto& [name, value] : values)
    EXPECT_EQ(symbols(*mTree).find(name)->get().param->int_value, value)
        << name;
  EXPECT_EQ(symbols(*mTree).type_of("S").size, 8u);
  EXPECT_EQ(expr_type(parse_expr("REAL(1, KIND=KIND(1D0))")).type,
            TY::DOUBLE);
  expect_errors({
    {{"EXTERNAL KIND", "PARAMETER (K = KIND(1D0))"},
     "line 2: PARAMETER 'K': 'KIND' is not an intrinsic function"},
    {{"PARAMETER (I = IAND(5, 3))", "PARAMETER (J = 1 / (I - 1))"},
     "line 2: division by zero in a constant expression"},
    {{"SUBROUTINE S(C)", "CHARACTER*(*) C", "PARAMETER (N = LEN(C, 4))"},
     "line 3: PARAMETER 'N': 'C' is not a constant"},
    {{"PARAMETER (K = 1 / (KIND(1.0) - 4))"},
     "line 1: division by zero in a constant expression"},
  });
  // gfortran: "Result of LEN overflows its kind"
  EXPECT_NE(error_of(source({"CHARACTER*300 C", "I = LEN(C, KIND=1)",
                             "END"})), "");
}

// each argument of an intrinsic subroutine has a keyword (ADR-058)
TEST_F(ParserSpecTest, KeywordArgumentsOfSubroutines) {
  mTree = parse(source({
    "CHARACTER*4 C", "CALL GETARG(VALUE=C, POS=1)",
    "CALL GET_COMMAND_ARGUMENT(1, STATUS=I)", "END",
  }));
  std::string text = printed();
  EXPECT_NE(text.find("(omitted)\n"), std::string::npos) << text;
  // in the order of the arguments
  EXPECT_LT(text.find("Lit { type=INTEGER, value=\"1\""),
            text.find("Var { name=\"C\"")) << text;
  expect_errors({
    {{"CALL GETARG(1, FOO=C)"}, "line 1: 'GETARG' has no argument 'FOO'"},
    {{"CALL GETARG(1, VALUE=C, VALUE=C)"},
     "line 1: the argument 'VALUE' of 'GETARG' is given twice"},
    {{"CALL GETARG(1, POS=2)"},
     "line 1: the argument 'POS' of 'GETARG' is given twice"},
    {{"CALL GETARG(POS=1, C)"},
     "line 1: argument without a keyword after one with a keyword in call to "
     "'GETARG'"},
    {{"EXTERNAL GETARG", "CALL GETARG(POS=1)"},
     "line 2: keyword argument 'POS' of 'GETARG' is not supported (only "
     "those of intrinsic procedures)"},
  });
}

// KIND= (Fortran 90) stands at the KIND argument's position; an optional
// argument omitted before it has no node (gfortran -std=legacy).
TEST_F(ParserSpecTest, KindKeywordArgument) {
  struct Case {
    const char* expr;
    TY type;
    std::size_t size;
    const char* tree;
  };
  const Case cases[] = {
    {"INT(2.5, KIND=8)", TY::INTEGER, 8, "INT(2.5,8)"},
    {"INT(2.5, K IND = (4+4))", TY::INTEGER, 8, "INT(2.5,(+ 4 4))"},
    {"NINT(2.5, KIND=2)", TY::INTEGER, 2, "NINT(2.5,2)"},
    {"ICHAR('A', KIND=8)", TY::INTEGER, 8, "ICHAR('A',8)"},
    {"LEN('A', KIND=1)", TY::INTEGER, 1, "LEN('A',1)"},
    {"INDEX('A', 'B', KIND=8)", TY::INTEGER, 8, "INDEX('A','B',_,8)"},
    {"INDEX('A', 'B', .TRUE., KIND=8)", TY::INTEGER, 8,
     "INDEX('A','B',.TRUE.,8)"},
    {"REAL(1, KIND=8)", TY::DOUBLE, 8, "REAL(1,8)"},
    {"AINT(1D0, KIND=4)", TY::REAL, 4, "AINT(1D0,4)"},
    {"ANINT(1.5, KIND=8)", TY::DOUBLE, 8, "ANINT(1.5,8)"},
    {"CMPLX(1.0, KIND=8)", TY::COMPLEX, 16, "CMPLX(1.0,_,8)"},
    {"CMPLX(1.0, 2.0, KIND=8)", TY::COMPLEX, 16, "CMPLX(1.0,2.0,8)"},
    {"CMPLX((1.0,2.0), KIND=4)", TY::COMPLEX, 8, "CMPLX((1.0,2.0),_,4)"},
    {"CMPLX(Z'3F800000', KIND=4)", TY::COMPLEX, 8,
     "CMPLX(Z'3F800000',_,4)"},
    {"FLOOR(2.5, KIND=8)", TY::INTEGER, 8, "FLOOR(2.5,8)"},
    {"SCAN('A', 'B', KIND=8)", TY::INTEGER, 8, "SCAN('A','B',_,8)"},
  };
  for (const Case& c : cases) {
    const ASTNode* e = parse_expr(c.expr, {}, "COMPLEX*32");
    EXPECT_EQ(expr_type(e).type, c.type) << c.expr;
    EXPECT_EQ(expr_type(e).size, c.size) << c.expr;
    EXPECT_EQ(sexpr(e), c.tree);
  }
  parse_expr("CMPLX(1.0, KIND=8)", {}, "COMPLEX*16");
  EXPECT_NE(printed().find("(omitted)\n"), std::string::npos);
  // folded like the positional form, also in declarations, where KIND is no
  // name that needs a type
  mTree = parse(source({
    "IMPLICIT NONE", "INTEGER K, N, I", "PARAMETER (N = 2)",
    "PARAMETER (K = INT(Z'FFFF', KIND=N))", "REAL A(INT(2.5, KIND=8))",
    "CHARACTER C", "C = CHAR(65, KIND=1)",
    "WRITE (INT(6.0, KIND=4), *) (INT(A(1), KIND=8), I = 1, 2)", "END",
  }));
  EXPECT_EQ(symbols(*mTree).find("K")->get().param->int_value, -1);
  expect_errors({
    // gfortran: Missing keyword name in actual argument list
    {{"K = INT(2.5, KIND=8, 3)"},
     "line 1: argument without a keyword after one with a keyword in call to "
     "'INT'"},
    {{"K = INT(2.5, KIND=8, KIND=8)"},
     "line 1: the argument 'KIND' of 'INT' is given twice"},
    {{"K = INT(2.5, 8, KIND=8)"},
     "line 1: the argument 'KIND' of 'INT' is given twice"},
    {{"K = INT(KIND=8)"}, "line 1: missing actual argument in call to 'INT'"},
    {{"K = INDEX('AB', KIND=8)"},
     "line 1: missing actual argument in call to 'INDEX'"},
    {{"K = INT(2.5, KIND=)"}, "line 1: unexpected ')'"},
    {{"K = INT(2.5, KIND=3)"}, "line 1: invalid kind 3 for INTEGER in INT"},
    {{"K = INT(2.5, KIND=N)"},
     "line 1: KIND argument of INT must be a constant"},
    {{"K = INT(2.5, KIND=1.0)"},
     "line 1: KIND argument of INT must be INTEGER, not REAL"},
    {{"Z = CMPLX((1.0,2.0), 1.0, KIND=8)"},
     "line 1: a second argument of CMPLX is not allowed when the first is "
     "COMPLEX"},
    {{"Z = 1.0 / CMPLX(0.0, KIND=8)"},
     "line 1: division by zero in a constant expression"},
    {{"PARAMETER (K = INT(70000.7, KIND=2))"},
     "line 1: constant expression exceeds the range of INTEGER*2"},
    // CHAR's KIND is checked too (gfortran: Invalid kind for CHARACTER)
    {{"CHARACTER C", "C = CHAR(65, 2)"},
     "line 2: invalid kind 2 for CHARACTER in CHAR"},
    {{"CHARACTER C", "C = CHAR(65, KIND=N)"},
     "line 2: KIND argument of CHAR must be a constant"},
    // the names that take none, other keywords and other procedures
    {{"X = ABS(1.5, KIND=4)"},
     "line 1: 'ABS' has no argument 'KIND'"},
    {{"EXTERNAL INT", "K = INT(2, KIND=8)"},
     "line 2: keyword argument 'KIND' of 'INT' is not supported (only those "
     "of intrinsic procedures)"},
    {{"CALL S(KIND=8)"},
     "line 1: keyword argument 'KIND' of 'S' is not supported (only those of "
     "intrinsic procedures)"},
    {{"INTEGER INT(3)", "K = INT(2, KIND=8)"},
     "line 2: expected ')', found '='"},
  });
}

// All other arguments of intrinsic functions have keywords, too (ADR-062).
// What they give is in test/programs/intrinsic_keywords.f.
TEST_F(ParserSpecTest, KeywordArgumentsOfFunctions) {
  const std::pair<const char*, const char*> cases[] = {
    {"MOD(P=5, A=17)", "MOD(17,5)"},
    {"ISHFTC(SIZE=4, I=9, SHIFT=1)", "ISHFTC(9,1,4)"},
    {"INDEX(BACK=.TRUE., STRING='A', SUBSTRING='B')",
     "INDEX('A','B',.TRUE.)"},
    {"INDEX('A', KIND=8, SUBSTRING='B')", "INDEX('A','B',_,8)"},
    {"ATAN(X=1.0)", "ATAN(1.0)"},
    {"ATAN(X=1.0, Y=2.0)", "ATAN(2.0,1.0)"},
    {"SELECTED_REAL_KIND(R=9)", "SELECTED_REAL_KIND(_,9)"},
    {"DBLE(A=Z'0')", "DBLE(Z'0')"},
    // in the order in which they are evaluated
    {"MAX(1, A4=4, A2=2)", "MAX(1,4,2)"},
    {"AMIN1(A2=2.0, A1=1.0)", "AMIN1(2.0,1.0)"},
  };
  for (const auto& [expr, tree] : cases)
    EXPECT_EQ(sexpr(parse_expr(expr)), tree) << expr;
  expect_errors({
    {{"K = MOD(P=5)"}, "line 1: missing actual argument in call to 'MOD'"},
    {{"K = MOD(17, A=5)"},
     "line 1: the argument 'A' of 'MOD' is given twice"},
    {{"K = MOD(A=17, 5)"},
     "line 1: argument without a keyword after one with a keyword in call to "
     "'MOD'"},
    {{"K = MOD(A=17, Q=5)"}, "line 1: 'MOD' has no argument 'Q'"},
    {{"X = ATAN(Y=1.0)"},
     "line 1: missing actual argument in call to 'ATAN'"},
    {{"K = MAX(A1=1, A3=2)"},
     "line 1: missing argument 'A2' in call to 'MAX'"},
    {{"K = MAX(1, A1=2)"},
     "line 1: the argument 'A1' of 'MAX' is given twice"},
    {{"K = MAX(1, A2=2, A2=2)"},
     "line 1: the argument 'A2' of 'MAX' is given twice"},
    {{"K = MAX(1, A02=2)"}, "line 1: 'MAX' has no argument 'A02'"},
    {{"K = MAX(1, B2=2)"}, "line 1: 'MAX' has no argument 'B2'"},
    {{"F(X) = X", "Y = F(X=1.0)"},
     "line 2: keyword argument 'X' of 'F' is not supported (only those of "
     "intrinsic procedures)"},
  });
}

// Constant expressions with arrays in them (ADR-062), beside
// test/programs/constant_arrays.f.
TEST_F(ParserSpecTest, ConstantsOfArrays) {
  auto value = [&](const std::string& expr) {
    mTree = parse(source({"INTEGER A(3, 4), B(0:4), V(2)",
                          "PARAMETER (N = " + expr + ")", "END"}));
    return symbols(*mTree).find("N")->get().param->int_value;
  };
  EXPECT_EQ(value("SUM(SHAPE(A))"), 7);
  EXPECT_EQ(value("ABS(-SUM(SHAPE(A)))*2 + SIZE(A + 1)"), 26);
  EXPECT_EQ(value("LBOUND(B(:), 1)"), 1);
  EXPECT_EQ(value("SIZE(A(:, V(1)))"), 3);
  EXPECT_EQ(value("SUM(RESHAPE(SHAPE(A), SHAPE(V)*0 + 2))"), 7);
  auto nested = [](int levels) {
    std::string bound = "2";
    for (int i = 0; i < levels; ++i)
      bound = "SIZE(SPREAD(1,1,\n     1" + bound + "))";
    return "PARAMETER (N = " + bound + ")";
  };
  mTree = parse(source({nested(15), "END"}));
  EXPECT_EQ(symbols(*mTree).find("N")->get().param->int_value, 2);
  expect_errors({
    {{nested(25)},
     "line 1: too many array functions within each other"},
  });
  const std::string arrays = "INTEGER A(3, 4), V(2)";
  expect_errors({
    {{arrays, "PARAMETER (N = SUM(A))"},
     "line 2: PARAMETER 'N': a reference to the intrinsic 'SUM' is not a "
     "constant"},
    {{arrays, "PARAMETER (N = SUM(SHAPE(A(1:J, :))))"},
     "line 2: PARAMETER 'N': a reference to the intrinsic 'SUM' is not a "
     "constant"},
    {{arrays, "PARAMETER (N = SIZE(A(V(1):3, 1)))"},
     "line 2: PARAMETER 'N': a reference to the intrinsic 'SIZE' is not a "
     "constant"},
    {{arrays, "INTEGER D(SUM(SHAPE(A) / 0))"},
     "line 2: integer division by zero"},
    {{arrays, "PARAMETER (N = SUM(SPREAD(SHAPE(A), 1, 40000)))"},
     "line 2: an array in a constant expression has more than 65535 "
     "elements"},
    {{arrays, "PARAMETER (N = SUM(SHAPE(A), 3))"},
     "line 2: the array argument of SUM has no dimension 3"},
  });
}

// INTEGERs do not wrap around in them: the value is exact or an error.
// Functions of bits keep theirs. gfortran computes beyond the kind in some of
// the places.
TEST_F(ParserSpecTest, ConstantsOfArraysInRange) {
  const std::string arrays = "INTEGER A(3, 4), V(300)";
  auto with = [&](const std::string& expr) {
    return source({arrays, "INTEGER*8 K", "PARAMETER (K =\n     1" + expr +
                   ")", "END"});
  };
  const std::pair<const char*, long long> values[] = {
    {"SUM(INT(SHAPE(A), 8)*2000000000)", 14000000000},
    {"SUM(SHAPE(A))*2000000000", 14000000000},
    {"MAXVAL(SHAPE(A)*500000000)", 2000000000},
    {"SUM(-SHAPE(A)*306783378)", -2147483646},
    {"SUM(SHAPE(A)*(-306783378) - 1)", -2147483648},
    {"SUM(NINT(SHAPE(A)*1E9, 8))", 7000000000},
    {"PRODUCT((SHAPE(A) - 3)*2000000000)", 0},
    {"SUM(SHAPE(A)**(-1))", 0},
    {"SUM(ISHFT(SHAPE(A), 30))", -1073741824},
    {"SUM(NOT(INT(SHAPE(A), 1)))", -9},
    {"SUM(IAND(SHAPE(A), Z'FFFFFFFF'))", 7},
    {"SUM(TRANSFER(-SHAPE(A), SHAPE(A)))", -7},
    {"KIND(SUM(INT(SHAPE(A), 1)))", 1},
    {"SUM(SHAPE(V, KIND=2))", 300},
    // 0 although the difference is not in the range
    {"SUM(DIM(SHAPE(A) - 1431655766, 1431655766 - SHAPE(A)))", 0},
    {"MAXVAL(DIM(SHAPE(A)*0 - 2147483647, 5))", 0},
    // the elements are not computed
    {"SIZE(SHAPE(A)*2000000000)", 2},
  };
  for (const auto& [expr, wanted] : values) {
    mTree = parse(with(expr));
    EXPECT_EQ(symbols(*mTree).find("K")->get().param->int_value, wanted)
        << expr;
  }
  const std::pair<const char*, int> errors[] = {
    {"SUM(SHAPE(A)*2000000000)", 4},
    {"SUM(SHAPE(A) + 2147483644)", 4},
    {"SUM(-SHAPE(A) - 2147483645)", 4},
    {"SUM(SHAPE(A)*0 + (2147483647 + 1))", 4},
    {"SUM(SHAPE(A)**31)", 4},
    {"SUM(INT(SHAPE(A), 8)**32)", 8},
    {"SUM(INT(SHAPE(A), 8) + 9223372036854775804_8)", 8},
    {"SUM(-(INT(SHAPE(A), 8) - 9223372036854775807_8 - 4))", 8},
    {"SUM(ABS(SHAPE(A) - 2147483647 - 4))", 4},
    {"SUM(ABS(INT(SHAPE(A) - 131, 1)))", 1},
    {"SUM(SIGN(SHAPE(A) - 2147483647 - 4, SHAPE(A)))", 4},
    {"SUM(DIM(SHAPE(A) + 2147483643, -SHAPE(A)))", 4},
    {"SUM(INT(SHAPE(V), 1))", 1},
    {"SUM(INT(SHAPE(V)*300, 2))", 2},
    {"SUM(INT(SHAPE(A), 2)*9000_2)", 2},
    {"SUM(INT(SHAPE(A)*1E9))", 4},
    {"SUM(INT(SHAPE(A)*1D19, 8))", 8},
    {"SUM(NINT(SHAPE(A)*1E9))", 4},
    {"SUM(FLOOR(SHAPE(A)*(-1E9)))", 4},
    {"SUM(CEILING(SHAPE(A)*1E9))", 4},
    {"PRODUCT(SHAPE(A)*100000)", 4},
    {"DOT_PRODUCT(SHAPE(A)*10000, SHAPE(A)*10000)", 4},
    {"SUM(MATMUL(SPREAD(SHAPE(A)*10000, 1, 2), SHAPE(A)*10000))", 4},
    {"SUM(SUM(SPREAD(SHAPE(A)*400000000, 2, 2), DIM=1))", 4},
    {"SUM(SHAPE(PACK(SPREAD(SHAPE(A), 1, 300), .TRUE.), KIND=1))", 1},
    {"SUM(MAXLOC(SPREAD(SHAPE(A), 2, 300), KIND=1, BACK=.TRUE.))", 1},
    {"SUM(COUNT(SPREAD(SHAPE(A), 1, 300) .GT. 0, 1, KIND=1))", 1},
  };
  auto error = [](const std::string& text) { return "line 3: " + text; };
  for (const auto& [expr, size] : errors)
    EXPECT_EQ(error_of(with(expr)),
              error("constant expression exceeds the range of INTEGER*" +
                    std::to_string(size))) << expr;
  // sums of 2**126 that pass 2**127 and that are 2**128
  for (const char* extents : {"2, 2", "2, 2, 2, 2"})
    for (const char* expr : {"DOT_PRODUCT(#, #)",
                             "SUM(MATMUL(SPREAD(#, 1, 2), #))"}) {
      std::string text = expr;
      for (std::size_t at; (at = text.find('#')) != std::string::npos;)
        text.replace(at, 1, "SHAPE(A, 8)*L");
      expect_errors({{{"INTEGER A(" + std::string(extents) + ")",
                       "INTEGER*8 K, L",
                       "PARAMETER (L = -4611686018427387904_8)",
                       "PARAMETER (K =\n     1" + text + ")"},
                      "line 4: constant expression exceeds the range of "
                      "INTEGER*8"}});
    }
  EXPECT_EQ(error_of(with("SUM(SHAPE(V, KIND=1))")),
            error("the value of SHAPE exceeds the range of INTEGER*1"));
  EXPECT_EQ(error_of(with("SUM(ICHAR(CHAR(SHAPE(V))))")),
            error("there is no character 300"));
  const std::pair<const char*, const char*> bits[] = {
    {"SUM(IBSET(SHAPE(A), SHAPE(A)*8))", "IBSET"},
    {"SUM(ISHFT(SHAPE(A), SHAPE(A)*9))", "ISHFT"},
    {"SUM(SHIFTL(SHAPE(A), SHAPE(A) - 4))", "SHIFTL"},
    {"SUM(IBITS(SHAPE(A), SHAPE(A), 29))", "IBITS"},
    {"SUM(ISHFTC(SHAPE(A), SHAPE(A), 3))", "ISHFTC"},
    {"SUM(MASKR(SHAPE(A)*9))", "MASKR"},
    {"SUM(DSHIFTL(SHAPE(A), SHAPE(A), SHAPE(A)*9))", "DSHIFTL"},
  };
  for (const auto& [expr, name] : bits)
    EXPECT_EQ(error_of(with(expr)),
              error("bit position or count of " + std::string(name) +
                    " is out of range")) << expr;
  // a bound: in INTEGER*4 this is 2
  expect_errors({
    {{"INTEGER A(3)", "DIMENSION B(SUM(SHAPE(A)*1431655766))"},
     "line 2: constant expression exceeds the range of INTEGER*4"},
  });
}

// The value of such a bound is found once. Each names the array before or
// after it twice: evaluated for each reference the time would double with
// every array, also when a chain is longer than MAX_BOUND_CHAIN or has no
// value.
TEST_F(ParserSpecTest, ChainsOfConstantsOfArrays) {
  auto dims = [](int from, int to, int by, const std::string& bound) {
    std::string text;
    for (int i = from; i != to; i += by) {
      std::string line = bound;
      for (std::size_t at; (at = line.find('#')) != std::string::npos;)
        line.replace(at, 1, "A" + std::to_string(i - 1));
      text += "      DIMENSION A" + std::to_string(i) + "(" + line + ")\n";
    }
    return text;
  };
  const std::string size = "SUM(SHAPE(#))+SUM(SHAPE(#))-3";
  expect_linear_parse([&](int n) {
    return "      DIMENSION A0(3)\n" + dims(1, n, 1, size) + "      END\n";
  }, 200);
  expect_linear_parse([&](int n) {
    return "      SUBROUTINE S(N)\n" + dims(n, 0, -1, size) +
           "      DIMENSION A0(3)\n      END\n";
  }, 100);
  expect_linear_parse([&](int n) {
    return "      SUBROUTINE S(N)\n" + dims(n, 0, -1, size) +
           "      DIMENSION A0(N)\n      END\n";
  }, 100);
  expect_linear_parse([](int n) {
    std::string text = "      INTEGER A(3, 4)\n      PARAMETER (N0 = 1)\n";
    for (int i = 1; i < n; ++i)
      text += "      PARAMETER (N" + std::to_string(i) +
              " = MAXVAL(SHAPE(A)*0 + N" + std::to_string(i - 1) + "))\n";
    return text + "      END\n";
  }, 200);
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
// Substrings in DATA and EQUIVALENCE
// ============================================================

// A constant substring is a DATA value of the length its bounds give
// (Fortran 90, gfortran -std=legacy accepts it).
TEST_F(ParserSpecTest, SubstringDataValues) {
  mTree = parse(source({
    "PARAMETER (N = 2)", "CHARACTER*2 A, B(3), C /'ABC'(1:1+1)/",
    "DATA A /'ABC'(2:)/, B /N*\"DEF\"(:N), 'X'(2:1)/", "END",
  }));
  std::vector<const Data*> data = nodes_of<Data>(body(*mTree));
  ASSERT_EQ(data.size(), 3u);
  EXPECT_EQ(list(data[0]->values), "'ABC'{1:(+ 1 1)}");
  EXPECT_EQ(list(data[1]->values), "'ABC'{2:_}");
  EXPECT_EQ(list(data[2]->values), "N*\"DEF\"{_:N} 'X'{2:1}");
  EXPECT_EQ(expr_type(data[0]->values.at(0)).size, 2u);
  EXPECT_EQ(expr_type(data[1]->values.at(0)).size, 2u);
  EXPECT_FALSE(expr_type(data[1]->values.at(0)).varlen);
  EXPECT_EQ(expr_type(data[2]->values.at(1)).size, 0u);
  expect_errors({
    {{"CHARACTER*2 C", "DATA C /'ABC'(1:9)/"},
     "line 2: substring end index 9 exceeds the length 3 of the string"},
    {{"CHARACTER*2 C", "DATA C /'ABC'(0:2)/"},
     "line 2: substring start index 0 is less than one"},
    {{"CHARACTER*2 C", "DATA C /'ABC'(1:N)/"},
     "line 2: substring in a DATA value list: 'N' is not a constant"},
    {{"CHARACTER*2 C", "DATA C /'ABC'(1.0:2)/"},
     "line 2: substring start index must be INTEGER, not REAL"},
    {{"CHARACTER*2 C", "DATA C /'ABC'(2)/"}, "line 2: expected '/', found '('"},
    {{"CHARACTER*2 C", "DATA C /'ABC'(1:2)(1:1)/"},
     "line 2: expected '/', found '('"},
    {{"CHARACTER*2 C", "DATA C /-'ABC'(1:2)/"},
     "line 2: sign before a non-numeric DATA value"},
    {{"CHARACTER*2 C", "DATA C /2*'ABC'(1:2)/"},
     "line 2: DATA statement has more values than variables"},
    {{"DATA I /'ABC'(1:2)/"},
     "line 1: incompatible types in DATA statement: CHARACTER value for "
     "INTEGER variable"},
    // gfortran takes no substring of a PARAMETER there
    {{"CHARACTER*3 P", "PARAMETER (P = 'ABC')", "CHARACTER*2 C",
      "DATA C /P(1:2)/"}, "line 4: expected '/', found '('"},
  });
}

// Substring bounds of an EQUIVALENCE item are checked against the length
// its name has at the end of the unit; the item must not be empty.
TEST_F(ParserSpecTest, EquivalenceSubstrings) {
  expect_errors({
    {{"IMPLICIT CHARACTER*1 (C)", "EQUIVALENCE (C(1:4), D)",
      "CHARACTER*10 C"}, ""},
    {{"IMPLICIT CHARACTER*1 (C)", "EQUIVALENCE (D, C(2)(1:4)), (E, F)",
      "CHARACTER*10 C(3)"}, ""},
    {{"EQUIVALENCE (C(1:4), D)", "CHARACTER*10 C"}, ""},
    {{"CHARACTER*10 C", "EQUIVALENCE (C(3:10), X), (C(1:), Y)"}, ""},
    {{"CHARACTER*10 C", "EQUIVALENCE (C(3:11), X)"},
     "line 2: substring end index 11 exceeds the length 10 of the string"},
    {{"IMPLICIT CHARACTER*1 (C)", "EQUIVALENCE (C(1:14), D)",
      "CHARACTER*10 C"},
     "line 2: substring end index 14 exceeds the length 10 of the string"},
    {{"IMPLICIT CHARACTER*1 (C)", "EQUIVALENCE (C(1:4), D)"},
     "line 2: substring end index 4 exceeds the length 1 of the string"},
    {{"IMPLICIT CHARACTER*10 (C)", "EQUIVALENCE (C(1:4), D)",
      "CHARACTER*2 C"},
     "line 2: substring end index 4 exceeds the length 2 of the string"},
    {{"CHARACTER*10 C", "EQUIVALENCE (C(0:1), D)"},
     "line 2: substring start index 0 is less than one"},
    {{"CHARACTER*10 C", "EQUIVALENCE (C(11:), D)"},
     "line 2: substring of length zero in EQUIVALENCE"},
    {{"CHARACTER*10 C", "EQUIVALENCE (C(3:2), D)"},
     "line 2: substring of length zero in EQUIVALENCE"},
    {{"EQUIVALENCE (C(1:4), D)"},
     "line 1: substring of a non-CHARACTER value"},
    {{"IMPLICIT CHARACTER*10 (C)", "EQUIVALENCE (C(1:4), D)",
      "DIMENSION C(3)"},
     "line 2: substring of the array 'C' in EQUIVALENCE"},
  });
}

// Constant substring bounds are checked in every place a substring stands.
TEST_F(ParserSpecTest, SubstringBoundsEverywhere) {
  expect_errors({
    {{"CHARACTER*10 C", "DATA C(1:11) /'A'/"},
     "line 2: substring end index 11 exceeds the length 10 of the string"},
    {{"CHARACTER*10 C", "DATA C(1:10) /'A'/"}, ""},
    {{"CHARACTER*10 C(2)", "DATA (C(I)(1:11), I = 1, 2) /2*'A'/"},
     "line 2: substring end index 11 exceeds the length 10 of the string"},
    {{"CHARACTER*10 C, F", "F(I) = C(1:11)"},
     "line 2: substring end index 11 exceeds the length 10 of the string"},
    {{"CHARACTER*10 F, C", "F(C) = C(1:11)"},
     "line 2: substring end index 11 exceeds the length 10 of the string"},
    {{"CHARACTER*10 F, C", "F(C) = C(1:10)"}, ""},
    // the length of a CHARACTER*(*) dummy is unknown, its first index is 1
    {{"SUBROUTINE S(C)", "CHARACTER*(*) C", "C(1:100) = 'A'",
      "PRINT *, C(1:100), C(0:N), C(0:)"}, ""},
    {{"SUBROUTINE S(C)", "CHARACTER*(*) C", "PRINT *, C(0:100)"},
     "line 3: substring start index 0 is less than one"},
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
    {"LEN(S)", TY::INTEGER, 4},      {"IABS(I)", TY::INTEGER, 4},
    {"sqrt(r)", TY::REAL, 4},        {"MAX1(D, R)", TY::INTEGER, 4},
    {"MOD(R, D)", TY::DOUBLE, 8},    {"FLOAT(I8)", TY::REAL, 4},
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

// gfortran -std=legacy: "'x' argument of 'sqrt' intrinsic must be REAL or
// COMPLEX", "In call to 'iabs', type mismatch in argument 'a'; pass
// 'INTEGER(2)' to 'INTEGER(4)'", "'x' argument of 'atan2' intrinsic must be
// the same type and kind as 'y'"
TEST_F(ParserSpecTest, IntrinsicArgumentTypeErrorsThrow) {
  const char* decls[] = {
    "INTEGER*2 I2", "REAL*16 Q", "COMPLEX C", "COMPLEX*16 Z",
    "LOGICAL L", "CHARACTER*4 S",
  };
  struct Case { const char* expr; const char* error; };
  const Case cases[] = {
    {"SQRT(I)", "argument of SQRT must be REAL or COMPLEX, not INTEGER"},
    {"LOG10(C)", "argument of LOG10 must be REAL, not COMPLEX"},
    {"ATAN2(1.0, 2.0D0)",
     "arguments of ATAN2 must have the same type and kind"},
    {"SIGN(I, I2)", "arguments of SIGN must have the same type and kind"},
    {"MAX0(1, 2.0)", "argument 2 of MAX0 must be INTEGER, not REAL"},
    {"AMAX1(R, 2)", "argument 2 of AMAX1 must be REAL, not INTEGER"},
    {"SIN(1)", "argument of SIN must be REAL or COMPLEX, not INTEGER"},
    {"IABS(I2)", "argument of IABS must be INTEGER, not INTEGER*2"},
    {"DSQRT(1.0)", "argument of DSQRT must be DOUBLE PRECISION, not REAL"},
    {"DSIN(Q)", "argument of DSIN must be DOUBLE PRECISION, not REAL*16"},
    {"ALOG(1.0D0)", "argument of ALOG must be REAL, not DOUBLE PRECISION"},
    {"CABS(Z)", "argument of CABS must be COMPLEX, not COMPLEX*16"},
    {"DIMAG(C)", "argument of DIMAG must be COMPLEX*16, not COMPLEX"},
    {"DPROD(1.0, 2)", "argument 2 of DPROD must be REAL, not INTEGER"},
    {"ABS(L)", "argument of ABS must be numeric, not LOGICAL"},
    {"REAL(S)", "argument of REAL must be numeric, not CHARACTER*4"},
    {"NINT(C)", "argument of NINT must be REAL, not COMPLEX"},
    {"FLOAT(R)", "argument of FLOAT must be INTEGER, not REAL"},
    {"CHAR(1.0)", "argument of CHAR must be INTEGER, not REAL"},
    {"LEN(1)", "argument of LEN must be CHARACTER, not INTEGER"},
    {"INDEX(S, 1)", "argument 2 of INDEX must be CHARACTER, not INTEGER"},
    {"ISHFTC(5, S)", "argument 2 of ISHFTC must be INTEGER, not CHARACTER*4"},
    {"ISHFTC(5, 1, L)", "argument 3 of ISHFTC must be INTEGER, not LOGICAL"},
    {"LGE(1, S)", "argument 1 of LGE must be CHARACTER, not INTEGER"},
    {"ICHAR(S)", "argument of ICHAR must be of length one"},
    {"SQRT(4HABCD)", "argument of SQRT must be REAL or COMPLEX, not "
                     "HOLLERITH"},
    {"MAX(1, 1HA)", "argument 2 of MAX must be INTEGER, REAL or CHARACTER, "
                    "not HOLLERITH"},
    {"CMPLX(C, 1.0)",
     "a second argument of CMPLX is not allowed when the first is COMPLEX"},
    // a complex constant with a DOUBLE PRECISION part is COMPLEX*16
    {"CABS((1D0, 0D0))", "argument of CABS must be COMPLEX, not COMPLEX*16"},
    {"CSQRT((1.0, 0D0))",
     "argument of CSQRT must be COMPLEX, not COMPLEX*16"},
  };
  for (const Case& c : cases) {
    std::string text;
    for (const char* d : decls) text += "      " + std::string(d) + "\n";
    text += "      PRINT *, " + std::string(c.expr) + "\n      END\n";
    EXPECT_EQ(error_of(text), "line 7: " + std::string(c.error)) << c.expr;
  }
  // INTRINSIC does not change the check (gfortran: Generic function 'sin'
  // is not consistent with a specific intrinsic interface)
  EXPECT_EQ(error_of(source({"INTRINSIC SIN", "X = SIN(1)", "END"})),
            "line 2: argument of SIN must be REAL or COMPLEX, not INTEGER");
  // accepted by gfortran: any kind for MAX1, MOD of REAL and DOUBLE, an
  // unknown length for ICHAR
  EXPECT_EQ(error_of(source({
    "INTEGER*8 I8", "CHARACTER*4 S", "DOUBLE PRECISION D",
    "PRINT *, MAX1(D, 1.0), MOD(1.0, D), MAX0(I8, 1), ICHAR(S(1:1))",
    "PRINT *, INT((1.0, 2.0)), CMPLX(1, 2.0), ICHAR('A'), SNGL(D)",
    "PRINT *, DREAL((1D0, 2D0)), DIMAG((1D0, 1D0)), DCONJG((1D0, 0.0))",
    "END",
  })), "");
  FunType z = expr_type(parse_expr("(1D0, 2.0)", {}, "COMPLEX*16"));
  EXPECT_EQ(z.type, TY::COMPLEX);
  EXPECT_EQ(z.size, 16u);
  EXPECT_EQ(expr_type(parse_expr("(1.0, 2)", {}, "COMPLEX")).size, 8u);
}

// ============================================================
// Constant folding, ranges and storage (parser-spec-followups)
// ============================================================

// INT(REAL(...) + 0.5) folds its argument once per level: trying both
// const_int and const_real at every level took 2**depth steps (depth 25
// took about a minute).
TEST_F(ParserSpecTest, NestedConversionFoldingIsLinear) {
  mConfig.SCMaxCol = 100000;
  // 2 k + 2 levels, up to 482 of Parser::MAX_NESTING
  auto nest = [](int k) {
    std::string e = "1";
    for (int i = 0; i < k; ++i) e = "INT(REAL(" + e + ")+0.5)";
    return e;
  };
  // many statements: a nest of 60 alone is dwarfed by the fixed work
  expect_linear_parse([&](int k) {
    std::string text = "      INTEGER N\n      PARAMETER (N = " + nest(k) +
                       ")\n";
    for (int i = 0; i < 20; ++i)
      text += "      X = 1.0/REAL(" + nest(k) + ")\n"
              "      Z = 2.0**REAL(ICHAR(CHAR(" + nest(k) + ")))\n";
    return text + "      END\n";
  }, 60);
  EXPECT_EQ(symbols(*mTree).find("N")->get().param->int_value, 1);
}

// gfortran -std=legacy: "Symbol 'x' has no IMPLICIT type", "Function 'f'
// has no IMPLICIT type".
TEST_F(ParserSpecTest, ImplicitNoneNamesInExecutableStatements) {
  expect_errors({
    {{"IMPLICIT NONE", "X = 1.0"}, "line 2: symbol 'X' has no IMPLICIT type"},
    {{"IMPLICIT NONE", "REAL X", "X = Y"},
     "line 3: symbol 'Y' has no IMPLICIT type"},
    {{"IMPLICIT NONE", "REAL X", "X = F(1.0)"},
     "line 3: function 'F' has no IMPLICIT type"},
    {{"IMPLICIT NONE", "CALL S(Y)"},
     "line 2: symbol 'Y' has no IMPLICIT type"},
    {{"IMPLICIT NONE", "INTEGER A(3)", "PRINT *, A(J)"},
     "line 3: symbol 'J' has no IMPLICIT type"},
    {{"IMPLICIT NONE", "DO 10 I = 1, 3", "10 CONTINUE"},
     "line 2: symbol 'I' has no IMPLICIT type"},
    {{"IMPLICIT NONE", "READ *, K"},
     "line 2: symbol 'K' has no IMPLICIT type"},
    {{"IMPLICIT NONE", "INTEGER I", "IF (L) I = 1"},
     "line 3: symbol 'L' has no IMPLICIT type"},
    {{"IMPLICIT NONE", "INTEGER I", "PRINT *, (I, J = 1, 2)"},
     "line 3: symbol 'J' has no IMPLICIT type"},
    {{"IMPLICIT NONE", "ASSIGN 10 TO K", "10 CONTINUE"},
     "line 2: symbol 'K' has no IMPLICIT type"},
    {{"FUNCTION F()", "IMPLICIT NONE", "F = 1"},
     "line 3: function 'F' has no IMPLICIT type"},
    {{"SUBROUTINE S(A)", "IMPLICIT NONE", "A = 1"},
     "line 3: symbol 'A' has no IMPLICIT type"},
    // statement function bodies and names too (gfortran: Variable type is
    // UNKNOWN in assignment)
    {{"IMPLICIT NONE", "REAL X, F", "F(Y) = Y + 1.0", "X = F(2.0)"},
     "line 3: symbol 'Y' has no IMPLICIT type"},
    {{"IMPLICIT NONE", "REAL F, Y", "F(Y) = Y + Z"},
     "line 3: symbol 'Z' has no IMPLICIT type"},
    {{"IMPLICIT NONE", "REAL Y", "F(Y) = Y"},
     "line 3: function 'F' has no IMPLICIT type"},
  });
  // gfortran's intrinsics beyond the F77 table need no type either
  EXPECT_EQ(error_of(source({
    "IMPLICIT NONE", "INTEGER I, J", "LOGICAL L", "DOUBLE PRECISION D",
    "I = IAND(J, 255) + ISHFT(J, 2)", "L = BTEST(J, 3)", "D = DFLOAT(J)",
    "END",
  })), "");
  // unless EXTERNAL makes the name a user function
  EXPECT_EQ(error_of(source({"IMPLICIT NONE", "EXTERNAL IAND", "INTEGER J",
                             "J = IAND(J, 1)", "END"})),
            "line 4: function 'IAND' has no IMPLICIT type");
  // CALL targets, intrinsics and EXTERNAL names passed as arguments need
  // no type; statement functions are not executable statements
  EXPECT_EQ(error_of(source({
    "SUBROUTINE S(F)", "IMPLICIT NONE", "EXTERNAL F", "REAL X",
    "X = SIN(1.0)", "CALL T(F)", "CALL U", "END",
  })), "");
}

// Every name of the GNU_INTRINSICS table with a call gfortran -std=legacy
// accepts under IMPLICIT NONE (the probe that built the table).
TEST_F(ParserSpecTest, GnuIntrinsicsNeedNoTypeUnderImplicitNone) {
  struct Case { const char* name; const char* args; };
  const Case cases[] = {
    {"ACCESS", "(S, S)"}, {"ACHAR", "(I)"}, {"ACOSD", "(X)"}, {"ACOSH", "(X)"},
    {"ACOSPI", "(X)"}, {"ADJUSTL", "(S)"}, {"ADJUSTR", "(S)"},
    {"ALGAMA", "(X)"}, {"ALL", "(LA)"}, {"AND", "(I, I)"}, {"ANY", "(LA)"},
    {"ASIND", "(X)"}, {"ASINH", "(X)"}, {"ASINPI", "(X)"}, {"ATAN2D", "(X, X)"},
    {"ATAN2PI", "(X, X)"}, {"ATAND", "(X)"}, {"ATANH", "(X)"},
    {"ATANPI", "(X)"}, {"BESJ0", "(X)"}, {"BESJ1", "(X)"}, {"BESJN", "(I, X)"},
    {"BESSEL_J0", "(X)"}, {"BESSEL_J1", "(X)"}, {"BESSEL_JN", "(I, X)"},
    {"BESSEL_Y0", "(X)"}, {"BESSEL_Y1", "(X)"}, {"BESSEL_YN", "(I, X)"},
    {"BESY0", "(X)"}, {"BESY1", "(X)"}, {"BESYN", "(I, X)"}, {"BGE", "(I, I)"},
    {"BGT", "(I, I)"}, {"BIT_SIZE", "(I)"}, {"BLE", "(I, I)"},
    {"BLT", "(I, I)"}, {"BTEST", "(I, I)"}, {"CCOTAN", "(Z)"},
    {"CDABS", "(ZZ)"}, {"CDCOS", "(ZZ)"}, {"CDEXP", "(ZZ)"}, {"CDLOG", "(ZZ)"},
    {"CDSIN", "(ZZ)"}, {"CDSQRT", "(ZZ)"}, {"CEILING", "(X)"}, {"CHDIR", "(S)"},
    {"CHMOD", "(S, S)"}, {"COMMAND_ARGUMENT_COUNT", "()"},
    {"COMPLEX", "(X, X)"}, {"COSD", "(X)"}, {"COSPI", "(X)"}, {"COTAN", "(X)"},
    {"COTAND", "(X)"}, {"COUNT", "(LA)"}, {"CSHIFT", "(A, 1)"},
    {"CTIME", "(I)"}, {"DACOSD", "(D)"}, {"DACOSH", "(D)"}, {"DASIND", "(D)"},
    {"DASINH", "(D)"}, {"DATAN2D", "(D, D)"}, {"DATAND", "(D)"},
    {"DATANH", "(D)"}, {"DBESJ0", "(D)"}, {"DBESJ1", "(D)"},
    {"DBESJN", "(I, X)"}, {"DBESY0", "(D)"}, {"DBESY1", "(D)"},
    {"DBESYN", "(I, X)"}, {"DCOSD", "(D)"}, {"DCOTAN", "(D)"},
    {"DCOTAND", "(D)"}, {"DERF", "(D)"}, {"DERFC", "(D)"}, {"DFLOAT", "(I)"},
    {"DGAMMA", "(D)"}, {"DIGITS", "(X)"}, {"DLGAMA", "(D)"},
    {"DOT_PRODUCT", "(A, A)"}, {"DSHIFTL", "(I, I, I)"},
    {"DSHIFTR", "(I, I, I)"}, {"DSIND", "(D)"}, {"DTAND", "(D)"},
    {"DTIME", "(A)"}, {"EOSHIFT", "(A, 1)"}, {"EPSILON", "(X)"}, {"ERF", "(X)"},
    {"ERFC", "(X)"}, {"ERFC_SCALED", "(X)"}, {"ETIME", "(A)"},
    {"EXPONENT", "(X)"}, {"FDATE", "()"}, {"FGET", "(S)"}, {"FGETC", "(I, C1)"},
    {"FINDLOC", "(A, 1)"}, {"FLOOR", "(X)"}, {"FNUM", "(I)"}, {"FPUT", "(S)"},
    {"FPUTC", "(I, C1)"}, {"FRACTION", "(X)"}, {"FSTAT", "(I, IS)"},
    {"FTELL", "(I)"}, {"GAMMA", "(X)"}, {"GETCWD", "(S)"}, {"GETGID", "()"},
    {"GETPID", "()"}, {"GETUID", "()"}, {"HOSTNM", "(S)"}, {"HUGE", "(X)"},
    {"HYPOT", "(X, X)"}, {"IACHAR", "('A', 2)"}, {"IALL", "(IA)"},
    {"IAND", "(I, I)"}, {"IANY", "(IA)"}, {"IARGC", "()"}, {"IBCLR", "(I, I)"},
    {"IBITS", "(I, I, I)"}, {"IBSET", "(I, I)"}, {"IEOR", "(I, I)"},
    {"IERRNO", "()"}, {"IMAG", "(Z)"}, {"IMAGPART", "(Z)"}, {"INT2", "(X)"},
    {"INT8", "(X)"}, {"IOR", "(I, I)"}, {"IPARITY", "(IA)"}, {"IRAND", "()"},
    {"ISATTY", "(I)"}, {"ISHFT", "(I, I)"}, {"ISHFTC", "(I, I)"},
    {"ISNAN", "(X)"}, {"IS_CONTIGUOUS", "(A)"}, {"IS_IOSTAT_END", "(I)"},
    {"IS_IOSTAT_EOR", "(I)"}, {"KILL", "(I, I)"}, {"KIND", "(X)"},
    {"LBOUND", "(A)"}, {"LEADZ", "(I)"}, {"LEN_TRIM", "(S)"}, {"LGAMMA", "(X)"},
    {"LINK", "(S, S)"}, {"LNBLNK", "(S)"}, {"LOC", "(X)"}, {"LOGICAL", "(L)"},
    {"LOG_GAMMA", "(X)"}, {"LSHIFT", "(I, I)"}, {"LSTAT", "(S, IS)"},
    {"MALLOC", "(I)"}, {"MASKL", "(I)"}, {"MASKR", "(I)"}, {"MATMUL", "(B, B)"},
    {"MAXEXPONENT", "(X)"}, {"MAXLOC", "(A)"}, {"MAXVAL", "(A)"},
    {"MCLOCK", "()"}, {"MCLOCK8", "()"}, {"MERGE", "(X, X, L)"},
    {"MERGE_BITS", "(I, I, I)"}, {"MINEXPONENT", "(X)"}, {"MINLOC", "(A)"},
    {"MINVAL", "(A)"}, {"MODULO", "(X, X)"}, {"NEAREST", "(X, X)"},
    {"NEW_LINE", "(S)"}, {"NORM2", "(A)"}, {"NOT", "(I)"}, {"OR", "(I, I)"},
    {"OUT_OF_RANGE", "(X, X)"}, {"PACK", "(A, LA)"}, {"PARITY", "(LA)"},
    {"POPCNT", "(I)"}, {"POPPAR", "(I)"}, {"PRECISION", "(X)"},
    {"PRODUCT", "(A)"}, {"RADIX", "(X)"}, {"RAN", "()"}, {"RAND", "()"},
    {"RANGE", "(X)"}, {"RANK", "(X)"}, {"REALPART", "(Z)"},
    {"RENAME", "(S, S)"}, {"REPEAT", "(S, I)"}, {"RESHAPE", "(IA, IA)"},
    {"RRSPACING", "(X)"}, {"RSHIFT", "(I, I)"}, {"SCALE", "(X, I)"},
    {"SCAN", "(S, S)"}, {"SECNDS", "(X)"}, {"SECOND", "()"},
    {"SELECTED_CHAR_KIND", "(S)"}, {"SELECTED_INT_KIND", "(I)"},
    {"SELECTED_LOGICAL_KIND", "(I)"}, {"SELECTED_REAL_KIND", "()"},
    {"SET_EXPONENT", "(X, I)"}, {"SHAPE", "(X)"}, {"SHIFTA", "(I, I)"},
    {"SHIFTL", "(I, I)"}, {"SHIFTR", "(I, I)"}, {"SIGNAL", "(I, I)"},
    {"SIND", "(X)"}, {"SINPI", "(X)"}, {"SIZE", "(A)"}, {"SIZEOF", "(X)"},
    {"SPACING", "(X)"}, {"SPREAD", "(I, I, I)"}, {"STAT", "(S, IS)"},
    {"STORAGE_SIZE", "(X)"}, {"SUM", "(A)"}, {"SYMLNK", "(S, S)"},
    {"SYSTEM", "(S)"}, {"TAND", "(X)"}, {"TANPI", "(X)"}, {"TIME", "()"},
    {"TIME8", "()"}, {"TINY", "(X)"}, {"TRAILZ", "(I)"}, {"TRANSFER", "(X, X)"},
    {"TRANSPOSE", "(B)"}, {"TRIM", "(S)"}, {"TTYNAM", "(I)"}, {"UBOUND", "(A)"},
    {"UMASK", "(I)"}, {"UNLINK", "(S)"}, {"UNPACK", "(A, LA, A)"},
    {"VERIFY", "(S, S)"}, {"XOR", "(I, I)"}, {"ZABS", "(ZZ)"}, {"ZCOS", "(ZZ)"},
    {"ZCOTAN", "(ZZ)"}, {"ZEXP", "(ZZ)"}, {"ZLOG", "(ZZ)"}, {"ZSIN", "(ZZ)"},
    {"ZSQRT", "(ZZ)"},
  };
  std::string head =
      "      IMPLICIT NONE\n      INTEGER I, IA(3), IS(13)\n"
      "      REAL X, A(3), B(3,3)\n      DOUBLE PRECISION D\n"
      "      COMPLEX Z\n      COMPLEX*16 ZZ\n      LOGICAL L, LA(3)\n"
      "      CHARACTER*4 S\n      CHARACTER*1 C1\n      INTEGER*2 I2\n"
      "      INTEGER*8 K8\n";
  for (const Case& c : cases)
    EXPECT_EQ(error_of(head + "      PRINT *, " + c.name + c.args +
                       "\n      END\n"), "")
        << c.name << c.args;
}

// gfortran: "Arithmetic overflow converting INTEGER(4) to INTEGER(2)",
// "... REAL(4) to INTEGER(2)", "... REAL(8) to REAL(4)", "Real constant
// overflows its kind".
TEST_F(ParserSpecTest, ConstantRangeOfTargetKind) {
  expect_errors({
    {{"INTEGER*2 I2", "DATA I2 /70000/"},
     "line 2: DATA value 70000 exceeds the range of INTEGER*2"},
    {{"INTEGER*1 I1", "DATA I1 /-129/"},
     "line 2: DATA value -129 exceeds the range of INTEGER*1"},
    {{"INTEGER*2 I2(3)", "DATA I2 /2*1, 40000/"},
     "line 2: DATA value 40000 exceeds the range of INTEGER*2"},
    {{"INTEGER*2 I2", "PARAMETER (N = 40000)", "DATA I2 /N/"},
     "line 3: DATA value 40000 exceeds the range of INTEGER*2"},
    {{"INTEGER*2 I2", "DATA I2 /1.0E10/"},
     "line 2: DATA value exceeds the range of INTEGER*2"},
    {{"REAL R", "DATA R /-1.0D300/"},
     "line 2: DATA value exceeds the range of REAL"},
    {{"INTEGER*2 I2", "I2 = INT(Z'FFFF')"},
     "line 2: assigned value 65535 exceeds the range of INTEGER*2"},
    {{"INTEGER*2 I2", "I2 = 1 + 40000"},
     "line 2: assigned value 40001 exceeds the range of INTEGER*2"},
    {{"INTEGER*2 I2(2)", "I2(1) = 40000"},
     "line 2: assigned value 40000 exceeds the range of INTEGER*2"},
    {{"INTEGER*2 I2", "I2 = 3.0E10 / 2"},
     "line 2: assigned value exceeds the range of INTEGER*2"},
    {{"X = 1.0D300 * 1.0"}, "line 1: assigned value exceeds the range of REAL"},
    {{"PARAMETER (R = 1.0D300)"},
     "line 1: PARAMETER 'R' value exceeds the range of REAL"},
    {{"X = 1.0E39"}, "line 1: real constant 1.0E39 overflows REAL"},
    {{"DATA X /3.4028236E38/"},
     "line 1: real constant 3.4028236E38 overflows REAL"},
    // a DOUBLE PRECISION Hollerith PARAMETER is a large REAL*8 value
    {{"DOUBLE PRECISION D", "PARAMETER (D = 8HABCDEFGH)", "X = D"},
     "line 3: assigned value exceeds the range of REAL"},
  });
  // in range, not constant, or a bit pattern: accepted by gfortran
  EXPECT_EQ(error_of(source({
    "INTEGER*2 I2", "INTEGER*1 I1", "LOGICAL*1 L1",
    "DATA I2 /32767/, I1 /-128/", "I2 = -32768", "I2 = I2 + 40000",
    "I2 = 4HABCD", "L1 = 300", "X = 3.0E38 * 10.0", "X = 3.4028235E38",
    "END",
  })), "");
  EXPECT_EQ(error_of(source({"INTEGER*2 I2", "DATA I2 /Z'1FFFF'/", "END"})),
            "");
}

// + - * / of constants are exact, past their kind's range too, as gfortran
// -std=legacy folds them; ** past the kind stays an error (gfortran: Result
// of exponentiation exceeds the range of INTEGER(4)).
TEST_F(ParserSpecTest, IntegerConstantArithmeticIsExact) {
  mTree = parse(source({
    "PARAMETER (I = 2147483647 + 1, L = -2147483647 - 2)",
    "PARAMETER (K = 65536 * 65536 + 3, M = (-2147483647 - 1) / (-1))",
    "INTEGER*2 J2", "PARAMETER (J2 = 30000, K2 = J2 + J2)",
    "PARAMETER (N = ISIGN(-2147483647 - 1, 1))",
    "CHARACTER*(2147483647+1) C",
    "J = 2147483647 + 1", "J = 1 / (2147483647 + 1 + 2147483647 + 1)",
    "J = 2**40", "END",
  }));
  const SymbolTable& st = symbols(*mTree);
  EXPECT_EQ(st.find("I")->get().param->int_value, 2147483648LL);
  EXPECT_EQ(st.find("L")->get().param->int_value, -2147483649LL);
  EXPECT_EQ(st.find("K")->get().param->int_value, 4294967299LL);
  EXPECT_EQ(st.find("M")->get().param->int_value, 2147483648LL);
  EXPECT_EQ(st.find("K2")->get().param->int_value, 60000);
  EXPECT_EQ(st.find("N")->get().param->int_value, 2147483648LL);
  EXPECT_EQ(st.type_of("C").size, 2147483648u);
  expect_errors({
    {{"INTEGER*2 I2", "PARAMETER (I2 = 32767 + 1)"},
     "line 2: PARAMETER 'I2' value 32768 exceeds the range of INTEGER*2"},
    {{"PARAMETER (I = 10**10)"},
     "line 1: constant expression exceeds the range of INTEGER*4"},
    // gfortran: "Result of IABS overflows its kind"
    {{"PARAMETER (I = ABS(-2147483647 - 1))"},
     "line 1: constant expression exceeds the range of INTEGER*4"},
    {{"PARAMETER (I = DIM(2147483647, -1))"},
     "line 1: constant expression exceeds the range of INTEGER*4"},
  });
}

// REAL ** and REAL intrinsics of constants fold (gfortran folds them too,
// with MPFR: zeros are exact).
TEST_F(ParserSpecTest, RealIntrinsicsAndPowersFold) {
  mTree = parse(source({
    "PARAMETER (A = SIN(0.0), B = 2.0**3, C = SQRT(4.0))",
    "PARAMETER (D = MAX(1.0, 2.5))",
    "PARAMETER (E = ATAN2(0.0, 1.0), F = AMOD(7.0, 4.0), G = 2.0**(-1))",
    "PARAMETER (N = INT(2.0**0.5 * 10.0), M = NINT(EXP(0.0)))",
    "DOUBLE PRECISION P, Q", "PARAMETER (P = DSQRT(2.0D0))",
    "PARAMETER (Q = REAL(1.1D0, 8))",
    "PARAMETER (S = SQRT(2.0), T = 0.1**2, U = 2.0**0.5)", "END",
  }));
  const SymbolTable& st = symbols(*mTree);
  EXPECT_EQ(st.find("A")->get().param->real_value, 0.0);
  EXPECT_EQ(st.find("B")->get().param->real_value, 8.0);
  EXPECT_EQ(st.find("C")->get().param->real_value, 2.0);
  EXPECT_EQ(st.find("D")->get().param->real_value, 2.5);
  EXPECT_EQ(st.find("E")->get().param->real_value, 0.0);
  EXPECT_EQ(st.find("F")->get().param->real_value, 3.0);
  EXPECT_EQ(st.find("G")->get().param->real_value, 0.5);
  EXPECT_EQ(st.find("N")->get().param->int_value, 14);
  EXPECT_EQ(st.find("M")->get().param->int_value, 1);
  EXPECT_EQ(st.find("P")->get().param->real_value, std::sqrt(2.0));
  EXPECT_EQ(st.find("Q")->get().param->real_value, 1.1);
  // default REAL results are rounded to float precision
  EXPECT_EQ(st.find("S")->get().param->real_value,
            static_cast<double>(std::sqrt(2.0f)));
  EXPECT_EQ(st.find("T")->get().param->real_value,
            static_cast<double>(0.1f * 0.1f));
  EXPECT_EQ(st.find("U")->get().param->real_value,
            static_cast<double>(std::sqrt(2.0f)));
  expect_errors({
    // gfortran: "Raising a negative REAL at (1) to a REAL power is
    // prohibited", "Argument of SQRT at (1) has a negative value"
    {{"PARAMETER (X = (-8.0)**(1.0/3.0))"},
     "line 1: a negative number cannot be raised to a REAL power"},
    {{"PARAMETER (X = 1.0/SIN(0.0))"},
     "line 1: division by zero in a constant expression"},
    {{"PARAMETER (X = AMOD(1.0, 0.0))"},
     "line 1: MOD argument P must not be zero"},
    {{"PARAMETER (X = 0.0**(-1))"},
     "line 1: division by zero in a constant expression"},
    // gfortran: "Arithmetic overflow converting REAL(8) to REAL(4)"
    {{"PARAMETER (X = SNGL(1.0D300))"},
     "line 1: constant expression exceeds the range of REAL"},
    // the KIND argument sizes the result: REAL(8) to REAL(4)
    {{"X = REAL(1D39, 4)"},
     "line 1: constant expression exceeds the range of REAL"},
    {{"X = REAL(1.0D300)"},
     "line 1: constant expression exceeds the range of REAL"},
  });
}

// The bit functions, string functions and kind inquiries fold in constant
// expressions with gfortran's values.
TEST_F(ParserSpecTest, ExtensionFunctionsFold) {
  struct Case { const char* expr; long long value; };
  const Case cases[] = {
    {"IAND(12, 10)", 8}, {"IOR(12, 10)", 14}, {"IEOR(12, 10)", 6},
    {"NOT(5)", -6}, {"ISHFT(1, 4)", 16}, {"ISHFT(-1, -28)", 15},
    {"ISHFT(1, 32)", 0}, {"ISHFTC(9, 1, 4)", 3}, {"IBSET(0, 31)", INT32_MIN},
    {"IBCLR(15, 0)", 14}, {"IBITS(255, 4, 3)", 7}, {"SHIFTA(-8, 1)", -4},
    {"SHIFTR(-1, 31)", 1}, {"POPCNT(-1)", 32}, {"LEADZ(1)", 31},
    {"TRAILZ(0)", 32}, {"MASKL(1)", INT32_MIN}, {"MODULO(-7, 3)", 2},
    {"FLOOR(-1.5)", -2}, {"CEILING(-1.5)", -1},
    {"LEN_TRIM('AB  ')", 2}, {"LEN(TRIM('AB  '))", 2},
    {"LEN(TRIM('AB ') // 'C')", 3}, {"SCAN('XYZ', 'ZY')", 2},
    {"VERIFY('AAB', 'A')", 3}, {"LEN(REPEAT('AB', 3))", 6},
    {"IACHAR(ADJUSTL('A'))", 65}, {"SELECTED_INT_KIND(9)", 4},
    {"SELECTED_REAL_KIND(10)", 8}, {"HUGE(1)", 2147483647},
    {"BIT_SIZE(1_8)", 64}, {"SIZE(A)", 12}, {"UBOUND(A, 2)", 5},
    {"DIGITS(1.0)", 24},
  };
  for (const Case& c : cases) {
    mTree = parse(source({"DIMENSION A(3,2:5)",
                          std::string("PARAMETER (K = ") + c.expr + ")",
                          "END"}));
    EXPECT_EQ(symbols(*mTree).find("K")->get().param->int_value, c.value)
        << c.expr;
  }
  expect_errors({
    {{"DIMENSION A(IAND(7, 3))", "CHARACTER*(LEN_TRIM('AB ')) C",
      "DATA A /3*1.0/"}, ""},
    // gfortran: "'pos' at (1) must be less than BIT_SIZE('i')"
    {{"I = IBSET(0, 32)"},
     "line 1: bit position or count of IBSET is out of range"},
    {{"PARAMETER (I = SHIFTL(1, -1))"},
     "line 1: bit position or count of SHIFTL is out of range"},
    {{"I = IBSET(0, 31)", "I = ISHFT(1, 32)", "I = ISHFTC(1, 4, 4)",
      "I = ISHFTC(1, -32)", "X = ISHFTC(1_8, 33)"}, ""},
    // gfortran: "The absolute value of SHIFT at (1) must be less than or
    // equal to SIZE at (2)", "... to BIT_SIZE('I')", "SIZE at (1) must be
    // positive", "'SIZE' at (1) must be less than or equal to BIT_SIZE('I')"
    {{"I = ISHFTC(1, 5, 4)"},
     "line 1: bit position or count of ISHFTC is out of range"},
    {{"I = ISHFTC(1, 33)"},
     "line 1: bit position or count of ISHFTC is out of range"},
    {{"I = ISHFTC(1, 1, 0)"},
     "line 1: bit position or count of ISHFTC is out of range"},
    {{"PARAMETER (I = ISHFTC(1, 1, 33))"},
     "line 1: bit position or count of ISHFTC is out of range"},
  });
}

// Bounds and lengths near 2**63 (UBSan: the differences overflowed); a size
// past 64 bits is unknown, STORAGE_SIZE wraps as in gfortran.
TEST_F(ParserSpecTest, ExtentsPastSixtyFourBits) {
  const char* a = "DIMENSION A(-9223372036854775807_8:9223372036854775807_8)";
  const char* c = "CHARACTER*(9223372036854775807_8) C";
  expect_errors({
    {{a, "DATA A(1) /1.0/"}, ""},
    {{a, "EQUIVALENCE (A(1), B), (A(2), D)", "COMMON B"}, ""},
    {{a, "K = SIZE(A)", "K = SIZE(A, 1)"}, ""},
    {{a, "PARAMETER (K = SIZE(A))"},
     "line 2: PARAMETER 'K': a reference to the intrinsic 'SIZE' is not a "
     "constant"},
    {{"DIMENSION A(4000000000_8, 4000000000_8)", "DATA A(1, 1) /1.0/"}, ""},
    {{"INTEGER*8 I", "DIMENSION A(2)",
      "DATA (A(1), I = 0, 9223372036854775807_8) /1.0/"}, ""},
    {{"CHARACTER*4 C",
      "PRINT *, C(9223372036854775807_8:-9223372036854775807_8)"}, ""},
    {{c, "X = STORAGE_SIZE(C)", "X = SIZEOF(C)"}, ""},
    // no trip: A(3) is not initialized
    {{"DIMENSION A(2)", "DATA (A(I), I = 3, 1, 5), A /1.0, 2.0/"}, ""},
  });
  mTree = parse(source({c, "PARAMETER (K = STORAGE_SIZE(C))", "END"}));
  EXPECT_EQ(symbols(*mTree).find("K")->get().param->int_value, -8);
}

// A DIMENSION after SIZEOF(X) or RANK(X) in a bound changes the bound.
TEST_F(ParserSpecTest, BoundsOfArraysDimensionedLater) {
  expect_errors({
    {{"DIMENSION B(SIZEOF(X))", "DIMENSION X(8)", "DATA B(32) /1.0/"}, ""},
    {{"DIMENSION B(SIZEOF(X)), D(SIZE(B))", "DIMENSION X(8)",
      "DATA D(32) /1.0/"}, ""},
    {{"DIMENSION B(RANK(X)+1)", "DIMENSION X(8, 2)", "DATA B(3) /1.0/"}, ""},
    {{"DIMENSION B(SIZEOF(X))", "DATA B(5) /1.0/"},
     "line 2: DATA element of 'B' above the array upper bound"},
  });
}

// A bound without a value gets one when the names it needs become arrays or
// PARAMETERs, however many bounds asked for it before.
TEST_F(ParserSpecTest, UnknownBoundsBecomeKnown) {
  const char* s = "SUBROUTINE S(N)";
  const char* chain = "DIMENSION D(SIZE(B)), E(SIZE(D))";
  const char* past = "DATA E(4) /1.0/";
  struct Case { std::vector<std::string> lines; int error; };
  const Case cases[] = {
    {{s, "DIMENSION B(SIZE(A))", chain, "DIMENSION A(3)", past}, 5},
    {{s, "DIMENSION B(SIZE(A))", chain, "REAL A(3)", past}, 5},
    {{s, "DIMENSION B(SIZE(A))", chain, "COMMON A(3)", past}, 5},
    {{s, "DIMENSION B(IABS(K))", chain, "PARAMETER (K = 3)", past}, 5},
    {{s, "DIMENSION B(SIZE(G, K))", chain, "DIMENSION G(3)",
      "PARAMETER (K = 1)", past}, 6},
    // a second name still unknown
    {{s, "DIMENSION B(SIZE(A)+SIZE(G))", chain, "DIMENSION A(2)",
      "PARAMETER (M = 1)", "DIMENSION H(SIZE(E)), G(1)", past}, 7},
    // an array of an INTERFACE body is another one
    {{s, "DIMENSION B(SIZE(A))", chain, "INTERFACE", "SUBROUTINE T(A)",
      "DIMENSION A(9), B(SIZE(A))", "END", "END INTERFACE", "DIMENSION A(3)",
      past}, 10},
    // the dummy IABS hides the intrinsic in the statement function only
    {{s, "DIMENSION B(IABS(-3)*SIZE(A)/SIZE(A))", chain, "DIMENSION A(3)",
      "F(IABS) = SIZE(E)", past}, 6},
    // values that change with X
    {{s, "DIMENSION B(SIZEOF(X))", chain, "DIMENSION X(8)",
      "DATA E(32) /1.0/"}, 0},
    {{s, "DIMENSION B(SIZEOF(X)-1)", chain, past}, 4},
  };
  for (const Case& c : cases) {
    std::string text;
    for (const std::string& line : c.lines)
      text += source({line});
    std::string line = "line " + std::to_string(c.error);
    EXPECT_EQ(error_of(text + source({"END"})),
              c.error == 0 ? "" : line + ": DATA element of 'E' above the "
                                         "array upper bound") << text;
  }
  // B keeps its value when X changes D, so IABS hidden by the dummy does not
  // matter (gfortran: "Division by zero"); without D the same
  for (const char* other : {"DIMENSION D(SIZEOF(X))", "INTEGER D"})
    expect_errors({
      {{s, "DIMENSION B(IABS(-3)*SIZEOF(Y)/SIZEOF(Y))", other,
        "DIMENSION X(8)", "Q(IABS) = 1/(SIZE(B)-3)"},
       "line 5: division by zero in a constant expression"},
    });
}

// An INTEGER operand of a REAL*4 or COMPLEX*8 operation is rounded to REAL*4
// first, an exponent is not (gfortran's values).
TEST_F(ParserSpecTest, IntegerOperandsAreConvertedFirst) {
  struct Case { const char* expr; long long value; };
  const Case cases[] = {
    {"16777217+0.5", 16777216}, {"0.5+16777217", 16777216},
    {"16777217/1.0", 16777216}, {"16777217+0.5D0", 16777217},
    {"MAX(16777217+0.25, 1.0)", 16777216}, {"16777217**1.0", 16777216},
    {"16777217+(0.0,0.0)", 16777216}, {"2.0**25", 33554432},
  };
  for (const Case& c : cases) {
    mTree = parse(source({std::string("PARAMETER (K = ") + c.expr + ")",
                          "END"}));
    EXPECT_EQ(symbols(*mTree).find("K")->get().param->int_value, c.value)
        << c.expr;
  }
}

// A minus sign makes room for the smallest value of the literal's kind in a
// DATA value list, not in an expression (gfortran).
TEST_F(ParserSpecTest, SmallestIntegersInData) {
  expect_errors({
    {{"DATA I /-2147483648/, J /- 2147483648_4/"}, ""},
    {{"INTEGER*1 I(3)", "DATA I /3*-128_1/"}, ""},
    {{"INTEGER*2 I /-32768_2/, J(2) /2*-32768/"}, ""},
    {{"PARAMETER (K = 8)", "INTEGER*8 I, J",
      "DATA I, J /-9223372036854775808_8, -9223372036854775808_K/"}, ""},
    {{"DATA X /-2147483648/"}, ""},
    {{"COMPLEX Z", "DATA Z /(-2147483648, 1)/"}, ""},
    {{"DATA I /-2147483649/"},
     "line 1: integer constant 2147483649 is too big for INTEGER*4"},
    {{"DATA I /2147483648/"},
     "line 1: integer constant 2147483648 is too big for INTEGER*4"},
    {{"DATA I /+2147483648/"},
     "line 1: integer constant 2147483648 is too big for INTEGER*4"},
    {{"INTEGER*1 I", "DATA I /-129_1/"},
     "line 2: integer constant 129_1 is too big for INTEGER*1"},
    {{"INTEGER*2 I", "DATA I /-2147483648/"},
     "line 2: DATA value -2147483648 exceeds the range of INTEGER*2"},
    {{"DATA I /-9223372036854775808_8/"},
     "line 1: DATA value -9223372036854775808 exceeds the range of INTEGER"},
    {{"I = -2147483648"},
     "line 1: integer constant 2147483648 is too big for INTEGER*4"},
    {{"PARAMETER (I = -2147483648)"},
     "line 1: integer constant 2147483648 is too big for INTEGER*4"},
    // gfortran: "Syntax error in DATA statement"
    {{"COMPLEX Z", "DATA Z /-(1.0, 1.0)/"},
     "line 2: sign before a COMPLEX constant in a DATA value list"},
  });
}

// A name whose length comes from IMPLICIT CHARACTER*(N) is an automatic
// object like one of CHARACTER*(N) C, unless a type statement types it.
TEST_F(ParserSpecTest, ImplicitLengthsMakeAutomaticObjects) {
  const char* s = "SUBROUTINE S(N)";
  const char* implicit = "IMPLICIT CHARACTER*(N) (C)";
  expect_errors({
    {{s, implicit, "DATA C /'A'/"},
     "line 3: automatic object 'C' with a non-constant length cannot be in "
     "DATA"},
    {{s, implicit, "EQUIVALENCE (C, D)"},
     "line 3: automatic object 'C' with a non-constant length cannot be in "
     "EQUIVALENCE"},
    {{s, implicit, "COMMON /B/ C"},
     "line 3: automatic object 'C' with a non-constant length cannot be in "
     "COMMON"},
    {{s, implicit, "DIMENSION C(3)", "SAVE C"},
     "line 4: automatic object 'C' with a non-constant length cannot have "
     "the SAVE attribute"},
    {{s, implicit, "CHARACTER*4 C", "DATA C /'A'/", "SAVE C"}, ""},
    {{s, implicit, "SAVE C", "INTEGER C"}, ""},
    {{s, implicit, "SAVE", "C = 'A'"}, ""},
    {{s, implicit, "PARAMETER (C = 'AB')"}, ""},
    {{"SUBROUTINE S(N, C)", implicit, "C = 'A'"}, ""},
  });
}

// Kind suffixes of constants (1_8, 1.0_K, .TRUE._4) and kind prefixes of
// character constants (1_'A') size the constant (gfortran -std=legacy).
TEST_F(ParserSpecTest, KindSuffixedLiterals) {
  struct Case { const char* expr; TY type; std::size_t size; };
  const Case cases[] = {
    {"2147483647_8", TY::INTEGER, 8}, {"4294967296_8", TY::INTEGER, 8},
    {"1_2", TY::INTEGER, 2}, {"1_K8", TY::INTEGER, 8},
    {"1.0_8", TY::DOUBLE, 8}, {"1._8", TY::DOUBLE, 8}, {".5E1_4", TY::REAL, 4},
    {"1.0_K8", TY::DOUBLE, 8}, {"1.0_16", TY::REAL, 16},
    {"1 . 0 _ 8", TY::DOUBLE, 8},
    {"(1.0_8, 2.0)", TY::COMPLEX, 16}, {"(1_8, 2)", TY::COMPLEX, 8},
  };
  for (const Case& c : cases) {
    FunType type =
        expr_type(parse_expr(c.expr, {"PARAMETER (K8 = 8)"}));
    EXPECT_EQ(type.type, c.type) << c.expr;
    EXPECT_EQ(type.size, c.size) << c.expr;
  }
  EXPECT_EQ(expr_type(parse_expr(".TRUE._1", {}, "LOGICAL")).size, 1u);
  EXPECT_EQ(expr_type(parse_expr("1_'AB'", {}, "CHARACTER*9")).size, 2u);
  expect_errors({
    {{"PARAMETER (K = 1)", "CHARACTER C*3", "DATA C /1_'ABC'/", "C = K_'A'",
      "C = 4_'A' // 1_'B'"}, ""},
    {{"DIMENSION A(5_8)", "DATA A /3_8*1.0_4, 2*-5_2/", "DO 10 I = 1_8, 5_2",
      "   10 CONTINUE", "WRITE (6_4, *) A(1_8)"}, ""},
    // _ in names, and after the length of a type statement, as before
    {{"X_8 = 1", "K_ = X_8", "INTEGER_8 = K_"}, ""},
    {{"INTEGER*4_8 C"}, ""},
    {{"I = 1_3"}, "line 1: invalid kind 3 of the constant 1_3"},
    {{"I = 1_0"}, "line 1: invalid kind 0 of the constant 1_0"},
    {{"X = 1.0_0"}, "line 1: invalid kind 0 of the constant 1.0_0"},
    {{"PARAMETER (K = 0)", "I = 1_K"},
     "line 2: invalid kind 0 of the constant 1_K"},
    {{"LOGICAL L", "L = .TRUE._0"},
     "line 2: invalid kind 0 of the constant .TRUE._0"},
    // the INTEGER parts of complex constants
    {{"COMPLEX Z", "Z = (-128_1, 127_1)", "Z = (-2147483648, 1_16)",
      "Z = (1, 9999999999_8)"}, ""},
    {{"COMPLEX Z", "Z = (1_7, 2.0)"},
     "line 2: invalid kind 7 of the constant 1_7"},
    {{"COMPLEX Z", "Z = (300_1, 2.0)"},
     "line 2: integer constant 300_1 is too big for INTEGER*1"},
    {{"COMPLEX Z", "Z = (2.0, 99999 999999)"},
     "line 2: integer constant 99999999999 is too big for INTEGER*4"},
    {{"COMPLEX Z", "Z = (2147483648, 1)"},
     "line 2: integer constant 2147483648 is too big for INTEGER*4"},
    {{"I = 1_16"}, "line 1: unsupported kind 16 of the constant 1_16"},
    {{"X = 1.0_2"}, "line 1: invalid kind 2 of the constant 1.0_2"},
    {{"X = 1.0D0_8"},
     "line 1: real constant 1.0D0_8 has a D exponent and a kind"},
    {{"X = 1.0E39_4"}, "line 1: real constant 1.0E39_4 overflows REAL"},
    {{"I = 32768_2"},
     "line 1: integer constant 32768_2 is too big for INTEGER*2"},
    {{"I = 1_K"},
     "line 1: kind 'K' of the constant 1_K is not an INTEGER constant"},
    {{"PARAMETER (R = 8.0)", "I = 1_R"},
     "line 2: kind 'R' of the constant 1_R is not an INTEGER constant"},
    {{"CHARACTER C", "C = 2_'A'"},
     "line 2: invalid kind 2 of a character constant"},
  });
  EXPECT_NE(error_of(source({"I = 1_", "END"})), "");
  EXPECT_NE(error_of(source({"I = 1_8_4", "END"})), "");
  EXPECT_NE(error_of(source({"GOTO 10_8", "   10 CONTINUE", "END"})), "");
}

// A bound or length whose intrinsic takes a non-INTEGER argument.
TEST_F(ParserSpecTest, NonIntegerArgumentsInBounds) {
  expect_errors({
    {{"SUBROUTINE S(C, D)", "CHARACTER*(*) C", "DOUBLE PRECISION D",
      "DIMENSION B(LEN(C)), E(INT(D)), F(ICHAR(C(1:1)))", "REAL G(SIZE(E))",
      "CHARACTER*(LEN_TRIM(C)) T"}, ""},
    {{"PROGRAM P", "CHARACTER*7 C", "DIMENSION A(3), B(LEN(C)), D(SIZE(A))",
      "DATA B /7*0.0/, D /3*0.0/"}, ""},
    {{"SUBROUTINE S(X)", "DIMENSION B(X)"},
     "line 2: bounds of array 'B' must be INTEGER"},
    {{"SUBROUTINE S(X)", "DIMENSION B(SQRT(X))"},
     "line 2: bounds of array 'B' must be INTEGER"},
  });
}

// CHARACTER*(expr) of a FUNCTION header and of IMPLICIT.
TEST_F(ParserSpecTest, NonConstantHeaderAndImplicitLengths) {
  mTree = parse(source({"CHARACTER*(N+1) FUNCTION F(N)", "F = 'A'", "END"}));
  auto* f = dynamic_cast<const Function*>(mTree->units.at(0));
  ASSERT_NE(f, nullptr);
  EXPECT_EQ(sexpr(f->length), "(+ N 1)");
  EXPECT_TRUE(f->return_type.varlen);
  EXPECT_NE(printed().find("length:"), std::string::npos);
  expect_errors({
    {{"CHARACTER*(INT(X)) FUNCTION F(X)", "F = 'A'"}, ""},
    {{"CHARACTER*(M) FUNCTION F()", "COMMON M", "F = 'A'"}, ""},
    // gfortran resolves the header first too: C has its implicit type
    {{"CHARACTER*(LEN(C)) FUNCTION F(C)", "CHARACTER*(*) C", "F = C"},
     "line 1: argument of LEN must be CHARACTER, not REAL"},
    {{"CHARACTER*(N) FUNCTION F(N)", "INTEGER N", "F = 'A'"}, ""},
    {{"SUBROUTINE S(N)", "IMPLICIT CHARACTER*(N) (C)", "C1 = 'A'"}, ""},
    {{"CHARACTER*(N) FUNCTION F(X)", "F = 'A'"},
     "line 1: 'N' in a CHARACTER length must be a constant, dummy argument "
     "or COMMON variable"},
    {{"CHARACTER*(X) FUNCTION F(X)", "F = 'A'"},
     "line 1: CHARACTER length must be INTEGER, not REAL"},
    // an INTERFACE gives the length, so F can be referenced
    {{"INTERFACE", "CHARACTER*(N) FUNCTION F(N)", "INTEGER N", "END",
      "END INTERFACE", "CHARACTER C*4", "C = F(3)"}, ""},
  });
}

TEST_F(ParserSpecTest, IntrinsicStatementTakesExtensionFunctions) {
  expect_errors({
    {{"INTRINSIC IAND, BTEST, LEN_TRIM", "I = IAND(5, 3)"}, ""},
    {{"INTRINSIC EXIT", "CALL EXIT(1)"}, ""},
    {{"INTRINSIC FOO"}, "line 1: 'FOO' is not an intrinsic function"},
  });
}

// gfortran: "Symbol 'y' at (1) has no IMPLICIT type", at the end of the
// unit for a name only specification statements use.
TEST_F(ParserSpecTest, ImplicitNoneNamesInSpecifications) {
  expect_errors({
    {{"IMPLICIT NONE", "DATA Y /1.0/"},
     "line 2: symbol 'Y' has no IMPLICIT type"},
    {{"IMPLICIT NONE", "DIMENSION A(3)"},
     "line 2: symbol 'A' has no IMPLICIT type"},
    {{"SUBROUTINE S(A)", "IMPLICIT NONE"},
     "line 1: symbol 'A' has no IMPLICIT type"},
    {{"SUBROUTINE S", "IMPLICIT NONE", "ENTRY E(B)"},
     "line 3: symbol 'B' has no IMPLICIT type"},
    {{"FUNCTION F()", "IMPLICIT NONE"},
     "line 1: symbol 'F' has no IMPLICIT type"},
    // typed after its use, or a procedure
    {{"IMPLICIT NONE", "DIMENSION A(3)", "COMMON /B/ X", "SAVE Y",
      "DATA Z /1.0/", "REAL A, X, Y, Z"}, ""},
    {{"SUBROUTINE S(F, G)", "IMPLICIT NONE", "EXTERNAL F", "CALL G"}, ""},
    {{"FUNCTION F()", "IMPLICIT NONE", "REAL F", "F = 1"}, ""},
  });
}

// gfortran: "Argument of SQRT at (1) has a negative value", "Arithmetic
// overflow converting COMPLEX(8) to COMPLEX(4)", "Arithmetic overflow".
TEST_F(ParserSpecTest, ConstantArgumentAndRangeErrors) {
  expect_errors({
    {{"X = SQRT(-1.0)"}, "line 1: argument of SQRT has a negative value"},
    {{"X = LOG(0.0)"},
     "line 1: argument of LOG must be greater than zero"},
    {{"X = ACOS(2.0)"},
     "line 1: argument of ACOS must be between -1 and 1"},
    {{"X = (-1.0)**0.5"},
     "line 1: a negative number cannot be raised to a REAL power"},
    {{"X = AMAX1(3.0E38, 1.0) * 10.0"},
     "line 1: constant expression exceeds the range of REAL"},
    {{"CHARACTER C*3", "X = 1.0 / LEN(C(1:0))"},
     "line 2: division by zero in a constant expression"},
    {{"COMPLEX C", "C = (1.0D300, 0.0D0)"},
     "line 2: assigned value exceeds the range of COMPLEX"},
    {{"COMPLEX C", "DATA C /(1.0D0, 1.0D300)/"},
     "line 2: DATA value exceeds the range of COMPLEX"},
    {{"COMPLEX C", "PARAMETER (C = (1.0D300, 0.0D0))"},
     "line 2: PARAMETER 'C' value exceeds the range of COMPLEX"},
    {{"DOUBLE COMPLEX Z", "COMPLEX C", "Z = (1.0D300, 0.0D0)",
      "C = (1.0D30, 0)", "X = SQRT(0.0)", "Y = LOG(X)", "X = 3.0E38 * 10.0",
      "X = (-1.0)**2"}, ""},
  });
}

// Argument types and type-dependent counts of the extension functions; an
// UNKNOWN argument passes, and so does the user's own function.
TEST_F(ParserSpecTest, ExtensionFunctionArgumentTypes) {
  for (const char* expr : {"COUNT(1)", "SIZE(1)", "TRIM(X)", "IAND(X, 1)",
                           "LEN_TRIM(I)", "SIND(I)", "BESSEL_JN(X, X)",
                           "BESSEL_YN(1, I)", "ATAND((1.0,2.0), 1.0)"})
    EXPECT_NE(error_of(source({std::string("PRINT *, ") + expr, "END"})), "")
        << expr;
  expect_errors({
    {{"LOGICAL L(3)", "DIMENSION A(3)", "CHARACTER C*3",
      "PRINT *, COUNT(L), SIZE(A), TRIM(C), IAND(I, 1), SIND(X)",
      "PRINT *, ATAND(X), ATAND(X, X), BESSEL_JN(1, X)",
      "PRINT *, TRIM(TRANSFER(X, C))"}, ""},
    {{"EXTERNAL SIZE, COUNT", "PRINT *, SIZE(1), COUNT(1)"}, ""},
  });
}

// KIND(F) in a PARAMETER leaves F open to a function reference but not to a
// CALL; a statement function's KIND(E) makes E a variable for good.
TEST_F(ParserSpecTest, InquiredNamesInParameters) {
  expect_errors({
    {{"PARAMETER (K = KIND(E))", "X = E(1.0)"}, ""},
    {{"P(Q) = KIND(E)", "PARAMETER (K = KIND(E))", "X = E(1.0)"},
     "line 3: 'E' is a variable, not a function or array"},
    {{"PARAMETER (K = KIND(F))", "CALL F(1.0)"},
     "line 2: 'F' is a function, not a subroutine"},
    {{"PARAMETER (K = KIND(F))", "F = 1"}, ""},
    // gfortran checks the length of a variable or constant only
    {{"CHARACTER*4 F", "X = ICHAR(F(1))"}, ""},
    {{"CHARACTER*4 C", "X = ICHAR(C)"},
     "line 2: argument of ICHAR must be of length one"},
    // INTEGER CHAR leaves a constant reference its length
    {{"INTEGER CHAR", "CHARACTER*(LEN(CHAR(65))) C",
      "PARAMETER (K = LEN(CHAR(I)))"}, ""},
  });
}

// More on them is in constructor_test.cpp and parameter_array_test.cpp.
TEST_F(ParserSpecTest, ArrayConstructorInParameter) {
  EXPECT_EQ(error_of(source({"PARAMETER (N = SUM((/1, 2/)))", "END"})), "");
  EXPECT_EQ(error_of(source({"PARAMETER (N = (/1, 2/))", "END"})),
            "line 1: PARAMETER 'N': an array constructor where a scalar "
            "constant is needed");
  EXPECT_EQ(error_of(source({"DIMENSION A(2)", "A = (/1, 2/)", "END"})), "");
}

// gfortran: "Division by zero" in executable statements, for quotients of
// constants only (Y/0.0 is accepted).
TEST_F(ParserSpecTest, ExecutableDivisionByConstantZero) {
  const char* message = "division by zero in a constant expression";
  struct Case { std::initializer_list<std::string> lines; int line; };
  const Case cases[] = {
    {{"X = 1.0/0.0"}, 1},
    {{"I = 1/0"}, 1},
    {{"IF (X .GT. 1.0/0.0) X = 1"}, 1},
    {{"CALL S(1/0)"}, 1},
    {{"PRINT *, 1.0/0.0"}, 1},
    {{"X = 1.0/SIN(0.0)"}, 1},
    {{"X = 1.0/(1.0-1.0)"}, 1},
    {{"X = 1.0/(COS(0.0) - 1.0)"}, 1},
    {{"DO 10 I = 1, 10/0", "10 CONTINUE"}, 1},
    {{"X = 0.0**(-1)"}, 1},
    {{"REAL A(3)", "A(1/0) = 1.0"}, 2},
    {{"COMPLEX C, Z", "PARAMETER (Z = (0.0, 0.0))", "C = 1.0/Z"}, 3},
    {{"COMPLEX C, Z", "PARAMETER (Z = CMPLX(0.0, 0.0))", "C = 1.0/(-Z)"}, 3},
  };
  for (const Case& c : cases) {
    std::vector<std::string> lines(c.lines);
    lines.push_back("END");
    std::string text;
    for (const std::string& line : lines) text += source({line});
    EXPECT_EQ(error_of(text), "line " + std::to_string(c.line) + ": " +
              message) << text;
  }
  EXPECT_EQ(error_of(source({"I = MOD(1, 0)", "END"})),
            "line 1: MOD argument P must not be zero");
  EXPECT_EQ(error_of(source({"X = Y/0.0", "I = J/0", "END"})), "");
}

// A COMPLEX PARAMETER (0.0, 0.0) is a zero divisor in a constant
// expression too (gfortran: Division by zero).
TEST_F(ParserSpecTest, ZeroComplexParameterDivisor) {
  expect_errors({
    {{"COMPLEX Z", "PARAMETER (Z = (0.0, 0.0))", "PARAMETER (Y = 1.0/Z)"},
     "line 3: division by zero in a constant expression"},
    {{"COMPLEX Z, W", "PARAMETER (Z = (0.0, 0.0), W = Z)",
      "PARAMETER (Y = 1.0/W)"},
     "line 3: division by zero in a constant expression"},
  });
  EXPECT_EQ(error_of(source({"COMPLEX Z", "PARAMETER (Z = (0.0, 1.0))",
                             "PARAMETER (Y = 1.0/Z)", "END"})), "");
}

// Once the unit-wide DATA step total is spent, each pass still gets a few
// steps: small DATA lists keep their count checks.
TEST_F(ParserSpecTest, DataChecksAfterUnitBudgetIsSpent) {
  std::string text = "      REAL A(20000)\n";
  for (int k = 0; k < 30; ++k)
    text += "      DATA (A(I), I = 1, 20000) /20000*1.0/\n";
  text += "      DATA X, Y /1.0/\n      END\n";
  EXPECT_EQ(error_of(text),
            "line 32: DATA statement has more variables than values");
}

// gfortran: "Equivalence for 'y' does not match ordering of COMMON 'b'",
// "Inconsistent equivalence rules", "Attempt to indirectly overlap COMMON
// blocks", "invalid extension to COMMON".
TEST_F(ParserSpecTest, EquivalenceAndCommonStorage) {
  expect_errors({
    {{"COMMON /B/ X, Y", "EQUIVALENCE (X, Y)"},
     "line 2: EQUIVALENCE of 'Y' does not match the ordering of COMMON /B/"},
    {{"COMMON /B/ X(2), Y", "EQUIVALENCE (X(2), Y)"},
     "line 2: EQUIVALENCE of 'Y' does not match the ordering of COMMON /B/"},
    {{"COMMON /B/ X", "COMMON /B/ Y", "EQUIVALENCE (X, Y)"},
     "line 3: EQUIVALENCE of 'Y' does not match the ordering of COMMON /B/"},
    {{"COMMON /B/ C1, C2", "CHARACTER*4 C1, C2",
      "EQUIVALENCE (C1(2:2), C2(1:1))"},
     "line 3: EQUIVALENCE of 'C2' does not match the ordering of COMMON "
     "/B/"},
    // gfortran words it so when one item is in COMMON
    {{"COMMON /B/ X, Y", "REAL A(2)", "EQUIVALENCE (A(1), X), (A(1), Y)"},
     "line 3: EQUIVALENCE of 'Y' does not match the ordering of COMMON /B/"},
    {{"COMMON /B/ A, B", "DOUBLE PRECISION A", "REAL Y(2)",
      "EQUIVALENCE (A, Y(1)), (B, Y(2))"},
     "line 4: EQUIVALENCE of 'B' does not match the ordering of COMMON /B/"},
    {{"REAL A(3), B(3)", "EQUIVALENCE (A(1), B(1)), (A(2), B(1))"},
     "line 2: inconsistent EQUIVALENCE of 'A' and 'B'"},
    {{"COMMON /B/ X", "COMMON /C/ Y", "EQUIVALENCE (X, Y)"},
     "line 3: EQUIVALENCE joins COMMON /B/ and COMMON /C/"},
    {{"COMMON X", "COMMON /C/ Y", "EQUIVALENCE (X, Z), (Z, Y)"},
     "line 3: EQUIVALENCE joins blank COMMON and COMMON /C/"},
    {{"COMMON /B/ X", "REAL A(2)", "EQUIVALENCE (A(2), X)"},
     "line 3: EQUIVALENCE of 'A' extends COMMON /B/ before its first "
     "element"},
    {{"COMMON /B/ C", "CHARACTER*8 C, D*4", "EQUIVALENCE (C(1:1), D(2:2))"},
     "line 3: EQUIVALENCE of 'D' extends COMMON /B/ before its first "
     "element"},
    // gfortran takes the absolute value of the offset and accepts it
    {{"COMMON /B/ B(3)", "DIMENSION A(3)", "EQUIVALENCE (B(-3), A(1))"},
     "line 3: EQUIVALENCE of 'A' extends COMMON /B/ before its first "
     "element"},
    // gfortran: "violates alignment requirements"
    {{"CHARACTER*8 C", "EQUIVALENCE (C(2:2), D), (C(3:3), I)",
      "DOUBLE PRECISION D"},
     "line 2: EQUIVALENCE of 'I' violates the alignment of its type"},
    {{"CHARACTER*8 C", "EQUIVALENCE (C(2:2), H), (C(4:4), D)",
      "DOUBLE PRECISION D", "INTEGER*2 H"}, ""},
    // "Rank mismatch in array reference", "Array 'a' at (1) with
    // non-constant bounds cannot be an EQUIVALENCE object"
    {{"REAL A(2,2)", "EQUIVALENCE (A(1), X)"},
     "line 2: element of 'A' in EQUIVALENCE has 1 subscript, the array 2 "
     "dimensions"},
    {{"EQUIVALENCE (A(1), X)"}, "line 1: 'A' in EQUIVALENCE is not an array"},
    {{"SUBROUTINE S(N)", "REAL A(N)", "EQUIVALENCE (A, X)"},
     "line 3: array 'A' in EQUIVALENCE must have constant bounds"},
    {{"SUBROUTINE S", "EQUIVALENCE (A, X)", "ENTRY E(A)"},
     "line 3: 'A' cannot be a dummy argument of ENTRY 'E'"},
    {{"SUBROUTINE S", "REAL A(*)", "ENTRY E"},
     "line 2: assumed-size array 'A' must be a dummy argument"},
    {{"SUBROUTINE S", "REAL A(*)", "ENTRY E(A)"}, ""},
    // "COMMON attribute conflicts with SAVE attribute in 'b'"
    {{"COMMON /B/ A", "EQUIVALENCE (A, B)", "SAVE B"},
     "line 3: 'B', which EQUIVALENCE joins to a COMMON variable, cannot be "
     "saved"},
    {{"SAVE C", "EQUIVALENCE (B, C), (A, B)", "COMMON /B/ A"},
     "line 1: 'C', which EQUIVALENCE joins to a COMMON variable, cannot be "
     "saved"},
    {{"COMMON /B/ A", "EQUIVALENCE (A, B), (C, D)", "SAVE C, /B/"}, ""},
    {{"COMMON /B/ A", "EQUIVALENCE (A, B)", "SAVE"}, ""},
  });
  // consistent layouts, extension past the end: accepted by gfortran
  EXPECT_EQ(error_of(source({
    "COMMON /B/ X, Y", "REAL A(2)", "EQUIVALENCE (A(1), X), (A(2), Y)",
    "COMMON /D/ P, Q(2,2)", "REAL E(5)",
    "EQUIVALENCE (E(2), Q(1,1)), (E(4), Q(1,2))",
    "COMMON /F/ S", "CHARACTER*8 S, T*4", "EQUIVALENCE (S(5:5), T(1:1))",
    "COMMON /G/ G1", "DOUBLE PRECISION G2", "EQUIVALENCE (G2, G1)",
    "REAL H(3), H2(3)", "EQUIVALENCE (H(1), H2(2)), (H(2), H2(3))", "END",
  })), "");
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
