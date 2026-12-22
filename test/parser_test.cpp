#include <filesystem>
#include <initializer_list>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ast.h>
#include <ast_debug_printer.h>
#include <exception.h>
#include <lexer.h>
#include <parser.h>
#include <source_file.h>
#include <symbol_table.h>

namespace f77i {

namespace {

// Joins code lines into fixed-form source: each line gets the 6-column
// prefix unless it already starts with a label field (5 chars + blank).
std::string source(std::initializer_list<std::string> lines) {
  std::string out;
  for (const std::string& line : lines) {
    if (line.size() >= 6 and line[5] == ' ' and
        line.find_first_not_of(" 0123456789") >= 5)
      out += line + "\n";
    else
      out += "      " + line + "\n";
  }
  return out;
}

// Compact prefix notation of an expression tree for table-driven checks.
std::string sexpr(const ASTNode* node) {
  if (node == nullptr) return "_";
  if (auto* n = dynamic_cast<const Lit*>(node)) return std::string(n->value);
  if (auto* n = dynamic_cast<const Var*>(node)) return std::string(n->name);
  if (auto* n = dynamic_cast<const UnaryOp*>(node)) {
    const char* op = n->op == UOP::NEG ? "neg" : n->op == UOP::POS ? "pos"
                                                                   : "not";
    return std::string("(") + op + " " + sexpr(n->expr) + ")";
  }
  if (auto* n = dynamic_cast<const BinaryOp*>(node)) {
    static const char* names[] = {
      "+", "-", "*", "/", "**", "eq", "ne", "gt", "ge", "lt", "le", "and",
      "or", "not", "eqv", "neqv", "//", "?",
    };
    return std::string("(") + names[static_cast<int>(n->op)] + " " +
           sexpr(n->left) + " " + sexpr(n->right) + ")";
  }
  if (auto* n = dynamic_cast<const Call*>(node)) {
    std::string out = std::string(n->name) + "(";
    for (std::size_t i = 0; i < n->arguments.size(); ++i)
      out += (i ? "," : "") + sexpr(n->arguments[i]);
    return out + ")";
  }
  if (auto* n = dynamic_cast<const Indexing*>(node)) {
    std::string out = sexpr(n->variable) + "[";
    for (std::size_t i = 0; i < n->indexes->indexes.size(); ++i)
      out += (i ? "," : "") + sexpr(n->indexes->indexes[i]);
    return out + "]";
  }
  if (auto* n = dynamic_cast<const Substring*>(node))
    return sexpr(n->target) + "{" + sexpr(n->first) + ":" + sexpr(n->last) +
           "}";
  return "<?>";
}

FunType expr_type(const ASTNode* node) {
  if (auto* n = dynamic_cast<const Lit*>(node)) return n->type;
  if (auto* n = dynamic_cast<const Var*>(node)) return n->rtype;
  if (auto* n = dynamic_cast<const UnaryOp*>(node)) return n->rtype;
  if (auto* n = dynamic_cast<const BinaryOp*>(node)) return n->rtype;
  if (auto* n = dynamic_cast<const Call*>(node)) return n->rtype;
  if (auto* n = dynamic_cast<const Indexing*>(node)) return n->rtype;
  if (auto* n = dynamic_cast<const Substring*>(node)) return n->rtype;
  return FunType(TY::VOID);
}

} // namespace

struct ParserTest : ::testing::Test {
protected:
  // The source text must outlive the tree: token values view into it.
  std::unique_ptr<TransUnit> parse(std::string text) {
    mSource = std::move(text);
    Lexer lexer(mConfig);
    mTokens = lexer.tokenize(mSource);
    lexer.append_eof(mTokens);
    Parser parser(mTokens);
    return parser.parse();
  }

  // Parses "decls; X = expr; END" and returns the assigned expression.
  const ASTNode* parse_expr(const std::string& expr,
                            std::initializer_list<std::string> decls = {}) {
    std::vector<std::string> lines(decls);
    std::string text;
    for (const std::string& d : lines) text += "      " + d + "\n";
    text += "      X = " + expr + "\n      END\n";
    mTree = parse(text);
    const auto* prog = dynamic_cast<const Prog*>(mTree->units.at(0));
    const auto* assign =
        dynamic_cast<const Assign*>(prog->body.stmts.back());
    return assign->expr;
  }

  // syntax_error message of parsing text, or "" when it parses.
  std::string error_of(std::string text) {
    try {
      parse(std::move(text));
    } catch (const syntax_error& e) {
      return e.what();
    }
    return "";
  }

  const CmpStmt& body(const TransUnit& tu, std::size_t unit = 0) {
    const ASTNode* u = tu.units.at(unit);
    if (auto* p = dynamic_cast<const Prog*>(u)) return p->body;
    if (auto* p = dynamic_cast<const Sub*>(u)) return p->body;
    if (auto* p = dynamic_cast<const Function*>(u)) return p->body;
    return dynamic_cast<const BlockData*>(u)->body;
  }

  Config mConfig;
  std::string mSource;
  std::vector<Token> mTokens;
  std::unique_ptr<TransUnit> mTree;
};

// ============================================================
// Program units
// ============================================================

TEST_F(ParserTest, ProgramUnit) {
  auto tu = parse(source({"PROGRAM HELLO", "X = 1", "END"}));
  ASSERT_EQ(tu->units.size(), 1u);
  auto* prog = dynamic_cast<Prog*>(tu->units[0]);
  ASSERT_NE(prog, nullptr);
  EXPECT_EQ(prog->name, "HELLO");
  EXPECT_EQ(prog->body.stmts.size(), 1u);
}

TEST_F(ParserTest, ImplicitMainProgram) {
  auto tu = parse(source({"X = 1", "Y = 2", "END"}));
  ASSERT_EQ(tu->units.size(), 1u);
  auto* prog = dynamic_cast<Prog*>(tu->units[0]);
  ASSERT_NE(prog, nullptr);
  EXPECT_TRUE(prog->name.empty());
  EXPECT_EQ(prog->body.stmts.size(), 2u);
}

TEST_F(ParserTest, SubroutineForms) {
  auto tu = parse(source({
    "SUBROUTINE A", "END",
    "SUBROUTINE B()", "END",
    "SUBROUTINE C(X, Y, Z)", "RETURN", "END",
  }));
  ASSERT_EQ(tu->units.size(), 3u);
  auto* a = dynamic_cast<Sub*>(tu->units[0]);
  auto* b = dynamic_cast<Sub*>(tu->units[1]);
  auto* c = dynamic_cast<Sub*>(tu->units[2]);
  ASSERT_TRUE(a and b and c);
  EXPECT_EQ(a->name, "A");
  EXPECT_TRUE(a->parameters.empty());
  EXPECT_TRUE(b->parameters.empty());
  ASSERT_EQ(c->parameters.size(), 3u);
  EXPECT_EQ(c->parameters[2], "Z");
  EXPECT_NE(dynamic_cast<Return*>(c->body.stmts.at(0)), nullptr);
}

TEST_F(ParserTest, BlockDataNamedAndUnnamed) {
  auto tu = parse(source({"BLOCK DATA INIT", "END", "BLOCKDATA", "END"}));
  ASSERT_EQ(tu->units.size(), 2u);
  auto* named = dynamic_cast<BlockData*>(tu->units[0]);
  auto* unnamed = dynamic_cast<BlockData*>(tu->units[1]);
  ASSERT_TRUE(named and unnamed);
  EXPECT_EQ(named->name, "INIT");
  EXPECT_TRUE(unnamed->name.empty());
}

TEST_F(ParserTest, MultipleUnitsWithImplicitMain) {
  auto tu = parse(source({
    "CALL S(1)", "END",
    "SUBROUTINE S(N)", "END",
    "INTEGER FUNCTION F(N)", "F = N", "END",
  }));
  ASSERT_EQ(tu->units.size(), 3u);
  EXPECT_NE(dynamic_cast<Prog*>(tu->units[0]), nullptr);
  EXPECT_NE(dynamic_cast<Sub*>(tu->units[1]), nullptr);
  EXPECT_NE(dynamic_cast<Function*>(tu->units[2]), nullptr);
}

TEST_F(ParserTest, BlankLinesAndCommentsBetweenUnits) {
  auto tu = parse("      SUBROUTINE A\n      END\n\nC comment\n      \n"
                  "      SUBROUTINE B\n      END\n");
  EXPECT_EQ(tu->units.size(), 2u);
}

TEST_F(ParserTest, TypedFunctions) {
  auto tu = parse(source({
    "INTEGER*2 FUNCTION F1(A)", "END",
    "CHARACTER*(*) FUNCTION F2(S)", "END",
    "CHARACTER*8 FUNCTION F3()", "END",
    "DOUBLE PRECISION FUNCTION F4(X)", "END",
    "REAL FUNCTION F5(X)", "END",
    "LOGICAL FUNCTION F6(X)", "END",
    "CHARACTER*(12) FUNCTION F7(X)", "END",
  }));
  ASSERT_EQ(tu->units.size(), 7u);
  auto fn = [&](std::size_t i) {
    return dynamic_cast<Function*>(tu->units[i]);
  };
  EXPECT_EQ(fn(0)->return_type.type, TY::INTEGER);
  EXPECT_EQ(fn(0)->return_type.size, 2u);
  EXPECT_EQ(fn(1)->return_type.type, TY::CHARACTER);
  EXPECT_TRUE(fn(1)->return_type.varlen);
  EXPECT_EQ(fn(2)->return_type.size, 8u);
  EXPECT_TRUE(fn(2)->parameters.empty());
  EXPECT_EQ(fn(3)->return_type.type, TY::DOUBLE);
  EXPECT_EQ(fn(4)->return_type.type, TY::REAL);
  EXPECT_EQ(fn(5)->return_type.type, TY::LOGICAL);
  EXPECT_EQ(fn(6)->return_type.size, 12u);
}

TEST_F(ParserTest, UntypedFunctionTypeFromBodyOrImplicit) {
  auto tu = parse(source({
    "FUNCTION F(X)", "INTEGER F", "F = 1", "END",
    "FUNCTION IFUN(X)", "IFUN = 1", "END",
    "FUNCTION G(X)", "G = X", "END",
  }));
  auto fn = [&](std::size_t i) {
    return dynamic_cast<Function*>(tu->units[i]);
  };
  EXPECT_EQ(fn(0)->return_type.type, TY::INTEGER);
  EXPECT_EQ(fn(1)->return_type.type, TY::INTEGER);
  EXPECT_EQ(fn(2)->return_type.type, TY::REAL);
}

TEST_F(ParserTest, FunctionWithoutArgumentListThrows) {
  EXPECT_EQ(error_of(source({"INTEGER FUNCTION F", "END"})),
            "line 1: FUNCTION 'F' requires an argument list");
}

TEST_F(ParserTest, MissingEndThrows) {
  EXPECT_EQ(error_of(source({"SUBROUTINE S", "X = 1"})),
            "line 2: missing END statement");
  EXPECT_EQ(error_of(source({"SUBROUTINE S"})),
            "line 1: missing END statement");
}

TEST_F(ParserTest, TwoMainProgramsThrow) {
  EXPECT_EQ(error_of(source({"X = 1", "END", "Y = 2", "END"})),
            "line 3: a second main program");
  EXPECT_EQ(error_of(source({"PROGRAM A", "END", "PROGRAM B", "END"})),
            "line 3: a second main program");
}

TEST_F(ParserTest, LabelledHeaderStatements) {
  auto tu = parse(source({"   10 PROGRAM P", "END",
                          "   20 SUBROUTINE S", "END"}));
  EXPECT_EQ(tu->units.at(0)->label, 10);
  EXPECT_EQ(tu->units.at(1)->label, 20);
}

TEST_F(ParserTest, HeaderInsideUnitThrows) {
  EXPECT_EQ(error_of(source({"SUBROUTINE S", "SUBROUTINE T", "END"})),
            "line 2: SUBROUTINE statement inside a program unit "
            "(missing END?)");
  EXPECT_EQ(error_of(source({"X = 1", "REAL FUNCTION F(X)", "END"})),
            "line 2: FUNCTION statement inside a program unit "
            "(missing END?)");
}

TEST_F(ParserTest, UnitsOwnSymbolTables) {
  auto tu = parse(source({
    "PROGRAM P", "INTEGER A(10)", "END",
    "SUBROUTINE S", "REAL A", "END",
  }));
  auto* prog = dynamic_cast<Prog*>(tu->units[0]);
  auto* sub = dynamic_cast<Sub*>(tu->units[1]);
  EXPECT_TRUE(prog->symbols.is_array("a"));
  EXPECT_EQ(prog->symbols.type_of("A").type, TY::INTEGER);
  EXPECT_FALSE(sub->symbols.is_array("A"));
  EXPECT_EQ(sub->symbols.type_of("A").type, TY::REAL);
}

// ============================================================
// Statements and labels
// ============================================================

TEST_F(ParserTest, LabelsAreCaptured) {
  auto tu = parse(source({"   10 CONTINUE", "1 0   X = 1", "   20 END"}));
  const CmpStmt& b = body(*tu);
  ASSERT_EQ(b.stmts.size(), 3u);
  EXPECT_EQ(b.stmts[0]->label, 10);
  EXPECT_EQ(b.stmts[1]->label, 10);
  // a labelled END stays a branch target
  EXPECT_NE(dynamic_cast<Continue*>(b.stmts[2]), nullptr);
  EXPECT_EQ(b.stmts[2]->label, 20);
}

TEST_F(ParserTest, LabelWithoutStatementThrows) {
  EXPECT_EQ(error_of(source({"   10 ", "END"})),
            "line 1: statement label 10 without a statement");
}

TEST_F(ParserTest, CallReturnStopContinue) {
  auto tu = parse(source({
    "SUBROUTINE S", "CALL A", "CALL B()", "CALL C(1, X, 'S', 2HAB)",
    "CONTINUE", "STOP", "STOP 7", "STOP 'BYE'", "RETURN", "END",
  }));
  const CmpStmt& b = body(*tu);
  ASSERT_EQ(b.stmts.size(), 8u);
  auto* c = dynamic_cast<Call*>(b.stmts[2]);
  ASSERT_NE(c, nullptr);
  EXPECT_EQ(c->name, "C");
  EXPECT_EQ(c->rtype.type, TY::VOID);
  EXPECT_EQ(c->arguments.size(), 4u);
  EXPECT_TRUE(dynamic_cast<Call*>(b.stmts[0])->arguments.empty());
  EXPECT_NE(dynamic_cast<Continue*>(b.stmts[3]), nullptr);
  EXPECT_EQ(dynamic_cast<Stop*>(b.stmts[4])->message, nullptr);
  EXPECT_EQ(sexpr(dynamic_cast<Stop*>(b.stmts[5])->message), "7");
  EXPECT_EQ(sexpr(dynamic_cast<Stop*>(b.stmts[6])->message), "'BYE'");
  EXPECT_NE(dynamic_cast<Return*>(b.stmts[7]), nullptr);
}

TEST_F(ParserTest, TypeDeclarations) {
  auto tu = parse(source({
    "INTEGER A, B(10), C(2, *)", "INTEGER*4 X, Y*2", "CHARACTER*8 S, T*3",
    "CHARACTER*8, U", "CHARACTER V*(*)", "REAL*8 D", "LOGICAL L",
    "COMPLEX Z", "DOUBLE PRECISION E", "END",
  }));
  auto* prog = dynamic_cast<Prog*>(tu->units[0]);
  const SymbolTable& st = prog->symbols;
  EXPECT_FALSE(st.is_array("A"));
  EXPECT_TRUE(st.is_array("B"));
  ASSERT_TRUE(st.is_array("C"));
  EXPECT_EQ(st.find("C")->get().dims->size(), 2u);
  EXPECT_EQ(st.type_of("X").size, 4u);
  EXPECT_EQ(st.type_of("Y").size, 2u);
  EXPECT_EQ(st.type_of("S").size, 8u);
  EXPECT_EQ(st.type_of("T").size, 3u);
  EXPECT_EQ(st.type_of("U").size, 8u);
  EXPECT_TRUE(st.type_of("V").varlen);
  EXPECT_EQ(st.type_of("D").type, TY::DOUBLE);
  EXPECT_EQ(st.type_of("D").size, 8u);
  EXPECT_EQ(st.type_of("L").type, TY::LOGICAL);
  EXPECT_EQ(st.type_of("Z").type, TY::COMPLEX);
  EXPECT_EQ(st.type_of("E").type, TY::DOUBLE);
  const CmpStmt& b = prog->body;
  ASSERT_EQ(b.stmts.size(), 13u);
  auto* c = dynamic_cast<Decl*>(b.stmts[2]);
  ASSERT_NE(c, nullptr);
  EXPECT_EQ(c->name, "C");
  ASSERT_NE(c->sizes, nullptr);
  EXPECT_NE(dynamic_cast<Star*>(c->sizes->indexes[1]), nullptr);
}

// Sizes are byte sizes, so *n kinds are distinct from the default kind
// unless n is the default size.
TEST_F(ParserTest, KindSizes) {
  auto tu = parse(source({
    "INTEGER I0", "INTEGER*4 I4", "INTEGER*1 I1", "LOGICAL L0",
    "LOGICAL*1 L1", "COMPLEX Z0", "COMPLEX*8 Z8", "COMPLEX*16 Z16",
    "REAL*8 R8", "DOUBLE PRECISION DP", "REAL*16 R16", "END",
  }));
  const SymbolTable& st = dynamic_cast<Prog*>(tu->units[0])->symbols;
  auto same = [&](const char* a, const char* b) {
    FunType ta = st.type_of(a);
    FunType tb = st.type_of(b);
    return ta.type == tb.type and ta.size == tb.size;
  };
  EXPECT_TRUE(same("I4", "I0"));
  EXPECT_FALSE(same("I1", "I0"));
  EXPECT_EQ(st.type_of("I1").size, 1u);
  EXPECT_FALSE(same("L1", "L0"));
  EXPECT_EQ(st.type_of("L1").size, 1u);
  EXPECT_TRUE(same("Z8", "Z0"));
  EXPECT_EQ(st.type_of("Z16").type, TY::COMPLEX);
  EXPECT_EQ(st.type_of("Z16").size, 16u);
  EXPECT_TRUE(same("R8", "DP"));
  EXPECT_EQ(st.type_of("R16").type, TY::REAL);
  EXPECT_EQ(st.type_of("R16").size, 16u);
  std::ostringstream out;
  ASTPrinter().print(out, tu.get());
  EXPECT_NE(out.str().find("type=LOGICAL*1, name=\"L1\""), std::string::npos);
  EXPECT_NE(out.str().find("type=INTEGER, name=\"I4\""), std::string::npos);
}

// Result kinds as gfortran -std=legacy computes them.
TEST_F(ParserTest, ArithmeticKeepsKinds) {
  struct Case { const char* expr; TY type; std::size_t size; };
  const std::initializer_list<std::string> decls = {
    "COMPLEX*16 Z16", "COMPLEX Z8", "REAL R", "REAL*16 Q16",
    "DOUBLE PRECISION D", "INTEGER*2 I2, J2", "INTEGER*8 I8", "INTEGER I",
  };
  const Case cases[] = {
    {"Z16 * R", TY::COMPLEX, 16},
    {"Z8 + D", TY::COMPLEX, 16},
    {"Z8 + R", TY::COMPLEX, 8},
    {"Z8 * Q16", TY::COMPLEX, 32},
    {"R + Q16", TY::REAL, 16},
    {"D + Q16", TY::REAL, 16},
    {"R + D", TY::DOUBLE, 8},
    {"I2 + J2", TY::INTEGER, 2},
    {"I2 + I", TY::INTEGER, 4},
    {"I8 + R", TY::REAL, 4},
    {"I2 .AND. I8", TY::INTEGER, 8},
    {"-I2", TY::INTEGER, 2},
  };
  for (const Case& c : cases) {
    FunType t = expr_type(parse_expr(c.expr, decls));
    EXPECT_EQ(t.type, c.type) << c.expr;
    EXPECT_EQ(t.size, c.size) << c.expr;
  }
  std::ostringstream out;
  ASTPrinter().print(out, mTree.get());
  EXPECT_NE(out.str().find("UnaryOp { op=NEG, rtype=INTEGER*2 }"),
            std::string::npos);
  EXPECT_NE(out.str().find("Var { name=\"I2\", type=INTEGER*2 }"),
            std::string::npos);
}

TEST_F(ParserTest, UnsupportedKindsThrow) {
  const char* decls[][2] = {
    {"INTEGER*3 X", "line 1: unsupported kind INTEGER*3"},
    {"LOGICAL*3 X", "line 1: unsupported kind LOGICAL*3"},
    {"REAL*3 X", "line 1: unsupported kind REAL*3"},
    {"REAL*2 X", "line 1: unsupported kind REAL*2"},
    {"COMPLEX*4 X", "line 1: unsupported kind COMPLEX*4"},
    {"INTEGER X*3", "line 1: unsupported kind INTEGER*3"},
  };
  for (const auto& d : decls)
    EXPECT_EQ(error_of(source({d[0], "END"})), d[1]) << d[0];
  EXPECT_EQ(error_of(source({"INTEGER*1 A", "INTEGER*8 B", "LOGICAL*2 C",
                             "REAL*16 E", "COMPLEX*32 F", "END"})), "");
}

TEST_F(ParserTest, DoublePrecisionTakesNoLength) {
  EXPECT_EQ(error_of(source({"DOUBLE PRECISION*8 X", "END"})),
            "line 1: length not allowed for DOUBLE PRECISION");
}

TEST_F(ParserTest, CommaAfterTypeOnlyForCharacterLength) {
  // gfortran -std=legacy accepts only CHARACTER*len, name
  EXPECT_EQ(error_of(source({"CHARACTER*4, A", "END"})), "");
  EXPECT_EQ(error_of(source({"INTEGER, X", "END"})),
            "line 1: expected variable name, found ','");
  EXPECT_EQ(error_of(source({"REAL*8, X", "END"})),
            "line 1: expected variable name, found ','");
  EXPECT_EQ(error_of(source({"CHARACTER, X", "END"})),
            "line 1: expected variable name, found ','");
}

TEST_F(ParserTest, DuplicateTypeThrows) {
  EXPECT_EQ(error_of(source({"INTEGER A", "REAL A", "END"})),
            "line 2: 'A' already has a type");
}

TEST_F(ParserTest, ArrayLowerUpperBoundsUnsupported) {
  EXPECT_EQ(error_of(source({"INTEGER A(0:10)", "END"})),
            "line 1: unsupported array bounds 'lower:upper'");
}

// ============================================================
// Statement classification
// ============================================================

TEST_F(ParserTest, StatementFunctionBeforeExecutable) {
  auto tu = parse(source({"F(X, Y) = X + Y", "Z = F(1.0, 2.0)", "END"}));
  const CmpStmt& b = body(*tu);
  auto* sf = dynamic_cast<StmtFunc*>(b.stmts.at(0));
  ASSERT_NE(sf, nullptr);
  EXPECT_EQ(sf->name, "F");
  ASSERT_EQ(sf->parameters.size(), 2u);
  EXPECT_EQ(sf->parameters[1], "Y");
  EXPECT_EQ(sf->rtype.type, TY::REAL);
  EXPECT_EQ(sexpr(sf->expr), "(+ X Y)");
  auto* use = dynamic_cast<Assign*>(b.stmts.at(1));
  EXPECT_EQ(sexpr(use->expr), "F(1.0,2.0)");
}

TEST_F(ParserTest, StatementFunctionShadowsIntrinsicType) {
  // gfortran types CHAR(2.0) by the statement function: REAL
  auto tu = parse(source({"CHAR(X) = X + 1.0", "Y = CHAR(2.0)", "END"}));
  auto* use = dynamic_cast<Assign*>(body(*tu).stmts.at(1));
  ASSERT_NE(use, nullptr);
  EXPECT_EQ(expr_type(use->expr).type, TY::REAL);
}

TEST_F(ParserTest, ArrayAssignmentIsNotStatementFunction) {
  auto tu = parse(source({"INTEGER A(5)", "A(1) = 2", "END"}));
  auto* a = dynamic_cast<Assign*>(body(*tu).stmts.at(1));
  ASSERT_NE(a, nullptr);
  EXPECT_EQ(sexpr(a->variable), "A[1]");
}

TEST_F(ParserTest, StatementFunctionAfterExecutableThrows) {
  EXPECT_EQ(error_of(source({"X = 1", "F(X) = 2", "END"})),
            "line 2: 'F' is not an array (statement function definition "
            "after an executable statement)");
}

TEST_F(ParserTest, KeywordNamedVariables) {
  auto tu = parse(source({
    "INTEGER IF(10)", "IF(I) = 1", "REAL = 2.0", "END = 3", "DO = 4",
    "CALL = REAL + END", "PROGRAM = IF(2)", "END",
  }));
  const CmpStmt& b = body(*tu);
  ASSERT_EQ(b.stmts.size(), 7u);
  EXPECT_EQ(sexpr(dynamic_cast<Assign*>(b.stmts[1])->variable), "IF[I]");
  EXPECT_EQ(sexpr(dynamic_cast<Assign*>(b.stmts[2])->variable), "REAL");
  EXPECT_EQ(sexpr(dynamic_cast<Assign*>(b.stmts[3])->variable), "END");
  EXPECT_EQ(sexpr(dynamic_cast<Assign*>(b.stmts[4])->variable), "DO");
  EXPECT_EQ(sexpr(dynamic_cast<Assign*>(b.stmts[5])->expr), "(+ REAL END)");
  EXPECT_EQ(sexpr(dynamic_cast<Assign*>(b.stmts[6])->expr), "IF[2]");
}

TEST_F(ParserTest, KeywordNamedUnitsAndArguments) {
  auto tu = parse(source({"SUBROUTINE READ(IF, DO)", "CALL WRITE(IF)",
                          "END"}));
  auto* sub = dynamic_cast<Sub*>(tu->units[0]);
  EXPECT_EQ(sub->name, "READ");
  EXPECT_EQ(sub->parameters[0], "IF");
  EXPECT_EQ(dynamic_cast<Call*>(sub->body.stmts[0])->name, "WRITE");
}

TEST_F(ParserTest, DoLoopClassifiedButUnsupported) {
  EXPECT_EQ(error_of(source({"DO 10 I = 1, 10", "   10 CONTINUE", "END"})),
            "line 1: unsupported statement 'DO'");
}

TEST_F(ParserTest, BlankInsensitiveDoThrowsClearly) {
  EXPECT_EQ(error_of(source({"DO 10 I = 1.10", "   10 CONTINUE", "END"})),
            "line 1: DO statement needs a ',' after the initial value "
            "(blank-insensitive assignment to a DO... variable is not "
            "supported)");
  EXPECT_EQ(error_of(source({"DO 10 I = F(1,2)", "   10 CONTINUE", "END"})),
            "line 1: DO statement needs a ',' after the initial value "
            "(blank-insensitive assignment to a DO... variable is not "
            "supported)");
  EXPECT_EQ(error_of(source({"DO10I = 1, 10", "   10 CONTINUE", "END"})),
            "line 1: blank-insensitive DO statement 'DO10I = ...' is not "
            "supported; write DO label var = ...");
}

TEST_F(ParserTest, UnsupportedStatementsThrow) {
  const char* stmts[] = {
    "IMPLICIT NONE", "PRINT *, X", "WRITE (6, *) X", "READ *, X",
    "IF (X .GT. 1) Y = 2", "GOTO 10", "DATA X /1.0/", "PARAMETER (N = 1)",
    "DIMENSION A(10)", "COMMON /B/ X", "DO WHILE (X .LT. 1)", "PAUSE",
  };
  for (const char* stmt : stmts) {
    std::string err = error_of(source({stmt, "END"}));
    EXPECT_EQ(err.rfind("line 1: unsupported statement '", 0), 0u)
        << stmt << " -> " << err;
  }
}

TEST_F(ParserTest, UnrecognizedStatementThrows) {
  EXPECT_EQ(error_of(source({"FOO BAR", "END"})),
            "line 1: unrecognized statement starting with 'FOO'");
  EXPECT_EQ(error_of(source({"= 3", "END"})), "line 1: unexpected '='");
}

// ============================================================
// Expressions
// ============================================================

TEST_F(ParserTest, PrecedenceTable) {
  struct Case { const char* expr; const char* tree; };
  const Case cases[] = {
    {"A + B * C", "(+ A (* B C))"},
    {"A * B + C", "(+ (* A B) C)"},
    {"A - B - C", "(- (- A B) C)"},
    {"A / B / C", "(/ (/ A B) C)"},
    {"A ** B ** C", "(** A (** B C))"},
    {"A * B ** C", "(* A (** B C))"},
    {"-A ** 2", "(neg (** A 2))"},
    {"-A * B", "(neg (* A B))"},
    {"-A + B", "(+ (neg A) B)"},
    {"+A", "(pos A)"},
    {"A ** -B", "(** A (neg B))"},
    {"A ** -B ** C", "(** A (neg (** B C)))"},
    {"A / -B / C", "(/ (/ A (neg B)) C)"},
    {"A - -B", "(- A (neg B))"},
    {"(A + B) * C", "(* (+ A B) C)"},
    {"A + B .LT. C * D", "(lt (+ A B) (* C D))"},
    {"A .LT. -B", "(lt A (neg B))"},
    {"S // T .EQ. U", "(eq (// S T) U)"},
    {"S // T // U", "(// (// S T) U)"},
    {".NOT. L .AND. M", "(and (not L) M)"},
    {".NOT. A .EQ. B", "(not (eq A B))"},
    {"L .AND. M .OR. N", "(or (and L M) N)"},
    {"L .OR. M .AND. N", "(or L (and M N))"},
    {"L .AND. .NOT. M", "(and L (not M))"},
    {"L .EQV. M .OR. N", "(eqv L (or M N))"},
    {"L .NEQV. M .EQV. N", "(eqv (neqv L M) N)"},
    {"A .GE. B .OR. C .NE. D", "(or (ge A B) (ne C D))"},
    {"A .AND. B + C .OR. D", "(or (and A (+ B C)) D)"},
    {"A + B // C", "(// (+ A B) C)"},
    {"A // B - C", "(// A (- B C))"},
    {"A ** -B * C", "(* (** A (neg B)) C)"},
    {"A * -B + C", "(+ (* A (neg B)) C)"},
  };
  for (const Case& c : cases)
    EXPECT_EQ(sexpr(parse_expr(c.expr)), c.tree) << c.expr;
}

TEST_F(ParserTest, NotOperandCannotStartWithNot) {
  // F77 l-factor is [.NOT.] l-primary; gfortran rejects .NOT. .NOT. L
  EXPECT_EQ(error_of(source({"X = .NOT. .NOT. L", "END"})),
            "line 1: unexpected '.NOT.'");
  // nor can it follow an arithmetic operator (resource/expression_6.f)
  EXPECT_EQ(error_of(source({"X = A .AND. B + .NOT. C .OR. D", "END"})),
            "line 1: unexpected '.NOT.'");
}

TEST_F(ParserTest, RelationalOperatorsDoNotAssociate) {
  EXPECT_EQ(error_of(source({"L = A .LT. B .LT. C", "END"})),
            "line 1: relational operators do not associate; use parentheses");
  EXPECT_EQ(sexpr(parse_expr("(A .LT. B) .EQV. (B .LT. C)")),
            "(eqv (lt A B) (lt B C))");
}

TEST_F(ParserTest, Literals) {
  struct Case { const char* expr; TY type; std::size_t size; };
  const Case cases[] = {
    {"42", TY::INTEGER, 4},
    {"4.2", TY::REAL, 4},
    {"4.2D0", TY::DOUBLE, 8},
    {"(1.0, 2.0)", TY::COMPLEX, 8},
    {"'HELLO'", TY::CHARACTER, 5},
    {"'IT''S'", TY::CHARACTER, 4},
    {"5HHELLO", TY::CHARACTER, 5},
    {".TRUE.", TY::LOGICAL, 4},
    {".FALSE.", TY::LOGICAL, 4},
  };
  for (const Case& c : cases) {
    const ASTNode* e = parse_expr(c.expr);
    ASSERT_NE(dynamic_cast<const Lit*>(e), nullptr) << c.expr;
    EXPECT_EQ(expr_type(e).type, c.type) << c.expr;
    EXPECT_EQ(expr_type(e).size, c.size) << c.expr;
  }
}

TEST_F(ParserTest, ResultTypes) {
  struct Case { const char* expr; TY type; };
  const std::initializer_list<std::string> decls = {
    "INTEGER I, J", "REAL R", "DOUBLE PRECISION D", "COMPLEX Z",
    "LOGICAL L", "CHARACTER*3 C",
  };
  const Case cases[] = {
    {"I + J", TY::INTEGER},
    {"I + R", TY::REAL},
    {"R * D", TY::DOUBLE},
    {"D - Z", TY::COMPLEX},
    {"I ** R", TY::REAL},
    {"-I", TY::INTEGER},
    {"I .LT. R", TY::LOGICAL},
    {"L .AND. L", TY::LOGICAL},
    {"I .AND. J", TY::INTEGER},
    {".NOT. L", TY::LOGICAL},
    {"C // C", TY::CHARACTER},
    {"C(1:2)", TY::CHARACTER},
    {"KFUN(R)", TY::INTEGER},
    {"AFUN(R)", TY::REAL},
    {"L + I", TY::UNKNOWN},
    {"1 // 2", TY::UNKNOWN},
    {"-L", TY::UNKNOWN},
    {"-C", TY::UNKNOWN},
    {"DBLE(I)", TY::DOUBLE},
    {"CMPLX(R, R)", TY::COMPLEX},
    {"CHAR(65)", TY::CHARACTER},
    {"ICHAR(C)", TY::INTEGER},
    {"LGE(C, C)", TY::LOGICAL},
    {"REAL(I)", TY::REAL},
    {"DINT(D)", TY::DOUBLE},
    {"CABS(Z)", TY::REAL},
    {"AIMAG(Z)", TY::REAL},
    // generic intrinsics are not resolved yet and fall back to implicit
    // typing of the name (kanban parser-intrinsic-types)
    {"ABS(I)", TY::REAL},
    {"MOD(I, J)", TY::INTEGER},
    {"AINT(R)", TY::REAL},
  };
  for (const Case& c : cases)
    EXPECT_EQ(expr_type(parse_expr(c.expr, decls)).type, c.type) << c.expr;
  EXPECT_EQ(expr_type(parse_expr("C // C // 'AB'", decls)).size, 8u);
}

TEST_F(ParserTest, DeclaredTypeOverridesIntrinsicType) {
  EXPECT_EQ(expr_type(parse_expr("DBLE(1)", {"INTEGER DBLE"})).type,
            TY::INTEGER);
}

TEST_F(ParserTest, ArrayElementVersusFunctionCall) {
  const std::initializer_list<std::string> decls = {"REAL A(10, 10)"};
  EXPECT_EQ(sexpr(parse_expr("A(I, J+1)", decls)), "A[I,(+ J 1)]");
  EXPECT_EQ(sexpr(parse_expr("B(I, J+1)", decls)), "B(I,(+ J 1))");
  EXPECT_EQ(sexpr(parse_expr("SIN(A(1, 2))", decls)), "SIN(A[1,2])");
  EXPECT_EQ(sexpr(parse_expr("F()")), "F()");
  EXPECT_EQ(sexpr(parse_expr("A", decls)), "A");
}

TEST_F(ParserTest, SubstringForms) {
  const std::initializer_list<std::string> decls = {
    "CHARACTER*8 S, T(5)",
  };
  EXPECT_EQ(sexpr(parse_expr("S(1:3)", decls)), "S{1:3}");
  EXPECT_EQ(sexpr(parse_expr("S(:3)", decls)), "S{_:3}");
  EXPECT_EQ(sexpr(parse_expr("S(I+1:)", decls)), "S{(+ I 1):_}");
  EXPECT_EQ(sexpr(parse_expr("S(:)", decls)), "S{_:_}");
  EXPECT_EQ(sexpr(parse_expr("T(2)(1:4)", decls)), "T[2]{1:4}");
  EXPECT_EQ(sexpr(parse_expr("T(2)", decls)), "T[2]");
  auto tu = parse(source({"CHARACTER*8 S, T(5)", "S(2:3) = 'AB'",
                          "T(1)(:2) = S", "END"}));
  const CmpStmt& b = body(*tu);
  EXPECT_EQ(sexpr(dynamic_cast<Assign*>(b.stmts[2])->variable), "S{2:3}");
  EXPECT_EQ(sexpr(dynamic_cast<Assign*>(b.stmts[3])->variable), "T[1]{_:2}");
}

TEST_F(ParserTest, SubstringOfNonCharacterThrows) {
  EXPECT_EQ(error_of(source({"X = Y(1:2)", "END"})),
            "line 1: substring of a non-CHARACTER value");
}

TEST_F(ParserTest, SyntaxErrorsCarryLineNumbers) {
  std::string err = error_of(source({"PROGRAM P", "X = 1", "Y = (2 + ",
                                     "END"}));
  EXPECT_EQ(err, "line 3: unexpected end of statement");
  err = error_of(source({"X = 1 2", "END"}));
  EXPECT_EQ(err, "line 1: unexpected '2'");
  err = error_of("      X = 1 +\n     +  * 2\n      END\n");
  EXPECT_EQ(err, "line 2: unexpected '*'");
}

TEST_F(ParserTest, UnbalancedParenthesesInResources) {
  const std::filesystem::path dir = F77I_RESOURCE_DIR;
  const char* expected[][2] = {
    {"invalid_6.f", "line 4: unexpected ')'"},
    {"invalid_7.f", "line 4: expected ')', found end of statement"},
    {"invalid_8.f", "line 4: unexpected ')'"},
  };
  for (const auto& e : expected) {
    SourceFile sf(dir / e[0], mConfig);
    Parser parser(sf.tokens());
    try {
      parser.parse();
      ADD_FAILURE() << e[0] << " parsed";
    } catch (const syntax_error& err) {
      EXPECT_EQ(std::string(err.what()), e[1]) << e[0];
    }
  }
}

TEST_F(ParserTest, AlternateReturnUnsupported) {
  EXPECT_EQ(error_of(source({"CALL S(*10)", "END"})),
            "line 1: unsupported alternate return argument '*'");
}

TEST_F(ParserTest, DebugPrinterShowsTree) {
  auto tu = parse(source({"CHARACTER*8 FUNCTION F(S)", "CHARACTER*(*) S",
                          "G(X) = X", "F = S(1:2)", "END"}));
  std::ostringstream out;
  ASTPrinter().print(out, tu.get());
  std::string text = out.str();
  EXPECT_NE(text.find("TransUnit"), std::string::npos);
  EXPECT_NE(text.find("return_type=CHARACTER*8"), std::string::npos);
  EXPECT_NE(text.find("Decl { type=CHARACTER*(*), name=\"S\" }"),
            std::string::npos);
  EXPECT_NE(text.find("StmtFunc { name=\"G\", params=[X], rtype=REAL }"),
            std::string::npos);
  EXPECT_NE(text.find("Substring { rtype=CHARACTER*(*) }"),
            std::string::npos);
}

// ============================================================
// Symbol table
// ============================================================

TEST(SymbolTableTest, ImplicitTyping) {
  SymbolTable st;
  EXPECT_EQ(st.type_of("I").type, TY::INTEGER);
  EXPECT_EQ(st.type_of("n2").type, TY::INTEGER);
  EXPECT_EQ(st.type_of("A").type, TY::REAL);
  EXPECT_EQ(st.type_of("zed").type, TY::REAL);
  st.set_implicit('A', 'C', FunType(TY::DOUBLE));
  EXPECT_EQ(st.type_of("B1").type, TY::DOUBLE);
  st.set_implicit('A', 'Z', std::nullopt);
  EXPECT_EQ(st.type_of("X").type, TY::UNKNOWN);
}

TEST(SymbolTableTest, CaseAndBlankInsensitive) {
  SymbolTable st;
  Symbol& sym = st.declare("Count");
  sym.type = FunType(TY::LOGICAL);
  sym.typed = true;
  EXPECT_EQ(st.type_of("COUNT").type, TY::LOGICAL);
  EXPECT_EQ(st.type_of("co unt").type, TY::LOGICAL);
  EXPECT_FALSE(st.find("other").has_value());
  EXPECT_EQ(st.size(), 1u);
}

} // namespace f77i
