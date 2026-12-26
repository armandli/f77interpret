#include <cstddef>

#include <filesystem>
#include <initializer_list>
#include <memory>
#include <sstream>
#include <streambuf>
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

#include <parser_fixture.h>

namespace f77i {

using parser_test::expr_type;
using parser_test::sexpr;
using parser_test::source;

namespace {

// The type of X in parse_expr for a value of type type: an assignment
// converts only to a fitting type (UNKNOWN values stay silent).
std::string target(TY type) {
  return type == TY::LOGICAL ? "LOGICAL"
       : type == TY::CHARACTER ? "CHARACTER*64" : "REAL";
}

// One fixed-form statement over as many continuation lines as it needs,
// 60 characters of code each: line k (from 0) holds code[60 k, 60 k + 60).
std::string continued(const std::string& code) {
  std::string out;
  for (std::size_t i = 0; i < code.size(); i += 60)
    out += (i == 0 ? "      " : "     +") + code.substr(i, 60) + "\n";
  return out;
}

std::string repeated(const std::string& text, int n) {
  std::string out;
  for (int i = 0; i < n; ++i)
    out += text;
  return out;
}

// Counts what is written to it, so that a large printout needs no memory.
struct CountingBuf : std::streambuf {
  std::size_t bytes = 0;
  std::size_t lines = 0;
  std::string last_line;  // the last line written, without its newline
  std::string line;

protected:
  int_type overflow(int_type c) override {
    if (c != traits_type::eof()) put(traits_type::to_char_type(c));
    return c;
  }
  std::streamsize xsputn(const char* text, std::streamsize n) override {
    for (std::streamsize i = 0; i < n; ++i)
      put(text[i]);
    return n;
  }
  void put(char c) {
    ++bytes;
    if (c != '\n') {
      line += c;
      return;
    }
    ++lines;
    last_line = line;
    line.clear();
  }
};

} // namespace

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
  EXPECT_EQ(error_of(source({"FUNCTION F", "END"})),
            "line 1: FUNCTION 'F' requires an argument list");
  // blanks are insignificant: this declares the variable FUNCTIONF, as in
  // gfortran (ADR-043)
  EXPECT_EQ(error_of(source({"INTEGER FUNCTION F", "END"})), "");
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
  EXPECT_EQ(error_of(source({"X = 1", "FUNCTION F(X)", "END"})),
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
  auto tu = parse(source({"   10 CONTINUE", "2 0   X = 1", "   30 END"}));
  const CmpStmt& b = body(*tu);
  ASSERT_EQ(b.stmts.size(), 3u);
  EXPECT_EQ(b.stmts[0]->label, 10);
  EXPECT_EQ(b.stmts[1]->label, 20);
  // a labelled END stays a branch target
  EXPECT_NE(dynamic_cast<Continue*>(b.stmts[2]), nullptr);
  EXPECT_EQ(b.stmts[2]->label, 30);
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
    "SUBROUTINE SUB(C, V)",
    "INTEGER A, B(10), C(2, *)", "INTEGER*4 X", "INTEGER*2 Y",
    "CHARACTER*8 S, T*3", "CHARACTER*8, U", "CHARACTER V*(*)", "REAL*8 D",
    "LOGICAL L", "COMPLEX Z", "DOUBLE PRECISION E", "END",
  }));
  auto* prog = dynamic_cast<Sub*>(tu->units[0]);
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
  auto* last = dynamic_cast<Bound*>(c->sizes->indexes[1]);
  ASSERT_NE(last, nullptr);
  EXPECT_EQ(last->lower, nullptr);
  EXPECT_NE(dynamic_cast<Star*>(last->upper), nullptr);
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
    "LOGICAL*1 L1", "LOGICAL*8 L8",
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
    {"-I2", TY::INTEGER, 2},
    {".NOT. L1", TY::LOGICAL, 1},
    {"L1 .AND. L8", TY::LOGICAL, 8},
    {"L1 .EQV. L1", TY::LOGICAL, 1},
    {"L1 .OR. .TRUE.", TY::LOGICAL, 4},
    {"I2 .LT. I8", TY::LOGICAL, 4},
  };
  for (const Case& c : cases) {
    FunType t = expr_type(parse_expr(c.expr, decls, target(c.type)));
    EXPECT_EQ(t.type, c.type) << c.expr;
    EXPECT_EQ(t.size, c.size) << c.expr;
  }
  parse_expr("-I2", decls);
  std::ostringstream out;
  ASTPrinter().print(out, mTree.get());
  EXPECT_NE(out.str().find("UnaryOp { op=NEG, rtype=INTEGER*2 }"),
            std::string::npos);
  EXPECT_NE(out.str().find("Var { name=\"I2\", type=INTEGER*2 }"),
            std::string::npos);
}

// CALL S((X)) passes the value of X, not X.
TEST_F(ParserTest, ArgumentsInParentheses) {
  std::initializer_list<std::string> decls = {"REAL B(3)", "CHARACTER*4 C",
                                              "EXTERNAL G"};
  for (auto [expr, tree] : std::initializer_list<
           std::pair<const char*, const char*>>{
           {"G((X), X, ((B)))", "G((paren X),X,(paren B))"},
           {"G((B(1)), B(1))", "G((paren B[1]),B[1])"},
           {"G((C(1:2)))", "G((paren C{1:2}))"},
           {"G((X + 1), (5))", "G((+ X 1),5)"},
           {"(X) + 1", "(+ X 1)"}})
    EXPECT_EQ(sexpr(parse_expr(expr, decls)), tree) << expr;
}

TEST_F(ParserTest, UnsupportedKindsThrow) {
  const char* decls[][2] = {
    {"INTEGER*3 X", "line 1: unsupported kind INTEGER*3"},
    {"LOGICAL*3 X", "line 1: unsupported kind LOGICAL*3"},
    {"REAL*3 X", "line 1: unsupported kind REAL*3"},
    {"REAL*2 X", "line 1: unsupported kind REAL*2"},
    {"COMPLEX*4 X", "line 1: unsupported kind COMPLEX*4"},
    // gfortran takes *len after an entity name only for CHARACTER
    {"INTEGER X*3", "line 1: length not allowed for INTEGER entity 'X'"},
    {"INTEGER*(4) X", "line 1: unsupported length specification"},
  };
  for (const auto& d : decls)
    EXPECT_EQ(error_of(source({d[0], "END"})), d[1]) << d[0];
  EXPECT_EQ(error_of(source({"INTEGER*1 A", "INTEGER*8 B", "LOGICAL*2 C",
                             "REAL*16 E", "COMPLEX*32 F", "END"})), "");
}

TEST_F(ParserTest, DoublePrecisionTakesNoLength) {
  EXPECT_EQ(error_of(source({"DOUBLE PRECISION*8 X", "END"})),
            "line 1: length not allowed for DOUBLE PRECISION");
  EXPECT_EQ(error_of(source({"DOUBLE PRECISION X*8", "END"})),
            "line 1: length not allowed for DOUBLE PRECISION entity 'X'");
  EXPECT_EQ(error_of(source({"DOUBLE COMPLEX*16 X", "END"})),
            "line 1: length not allowed for DOUBLE COMPLEX");
  EXPECT_EQ(error_of(source({"DOUBLE COMPLEX X*16", "END"})),
            "line 1: length not allowed for DOUBLE COMPLEX entity 'X'");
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

// Blanks are insignificant (F77 3.1.6, ADR-043): DO 10 I = 1.10 assigns
// DO10I, as in gfortran; with a ',' after the initial value it is a DO loop
// however it is spaced.
TEST_F(ParserTest, BlankInsensitiveDoStatements) {
  auto tu = parse(source({"DO 10 I = 1.10", "DO 1 0 I = F(1,2)",
                          "DO10I = 1, 10", "   10 CONTINUE", "END"}));
  const CmpStmt& b = body(*tu);
  ASSERT_EQ(b.stmts.size(), 3u);
  EXPECT_EQ(sexpr(dynamic_cast<Assign*>(b.stmts[0])->variable), "DO10I");
  EXPECT_EQ(sexpr(dynamic_cast<Assign*>(b.stmts[1])->variable), "DO10I");
  EXPECT_NE(dynamic_cast<Do*>(b.stmts[2]), nullptr);
  EXPECT_EQ(error_of(source({"DO 10, I = 1.10", "   10 CONTINUE", "END"})),
            "line 1: DO statement needs a ',' after the initial value");
}

// Keywords glued to names and names spread over blanks and continuation
// lines (resource/subroutine_4.f), as gfortran reads them (ADR-043).
TEST_F(ParserTest, BlankInsensitiveStatements) {
  auto tu = parse(
      "      SUBROUTINESUB(I)\n"
      "      INTEGER*4 int9\n"
      "     +          int10\n"
      "      L O G I C A L L\n"
      "      ASSIGN10TOK\n"
      "      IF(L)GOTO10\n"
      "      CALLOTHER(1)\n"
      "      G O T O 1 0\n"
      "   10 CONTINUE\n"
      "      INT9INT10 = 1 000\n"
      "      E N D\n");
  auto* sub = dynamic_cast<Sub*>(tu->units.at(0));
  ASSERT_NE(sub, nullptr);
  EXPECT_EQ(sub->name, "SUB");
  EXPECT_EQ(sub->symbols.type_of("INT9INT10").type, TY::INTEGER);
  EXPECT_EQ(sub->symbols.type_of("L").type, TY::LOGICAL);
  const CmpStmt& b = sub->body;
  ASSERT_EQ(b.stmts.size(), 8u);
  EXPECT_NE(dynamic_cast<AssignLabel*>(b.stmts[2]), nullptr);
  EXPECT_NE(dynamic_cast<If*>(b.stmts[3]), nullptr);
  EXPECT_EQ(dynamic_cast<Call*>(b.stmts[4])->name, "OTHER");
  EXPECT_NE(dynamic_cast<Goto*>(b.stmts[5]), nullptr);
  EXPECT_EQ(sexpr(dynamic_cast<Assign*>(b.stmts[7])->expr), "1000");
  // error messages show the joined name
  EXPECT_EQ(error_of(source({"I N T = 1 2 3 J K L", "END"})),
            "line 1: unexpected 'JKL'");
  EXPECT_EQ(error_of("      X = A\n     +B C +\n      END\n"),
            "line 2: unexpected end of statement");
}

TEST_F(ParserTest, UnsupportedStatementsThrow) {
  // every F77 statement is parsed; keyword statements outside F77 are not
  // (INTERFACE blocks are a supported extension, ADR-036)
  EXPECT_EQ(error_of(source({"INCLUDE 'x.f'", "END"})),
            "line 1: unsupported statement 'INCLUDE'");
  EXPECT_EQ(error_of(source({"TYPE *, X", "END"})),
            "line 1: TYPE statement (a DEC extension of PRINT) is not "
            "supported; use PRINT");
}

TEST_F(ParserTest, UnrecognizedStatementThrows) {
  // blanks are insignificant: the statement starts with FOOBAR
  EXPECT_EQ(error_of(source({"FOO BAR", "END"})),
            "line 1: unrecognized statement starting with 'FOOBAR'");
  EXPECT_EQ(error_of(source({"= 3", "END"})), "line 1: unexpected '='");
}

// ============================================================
// Expressions
// ============================================================

TEST_F(ParserTest, PrecedenceTable) {
  struct Case { const char* expr; const char* tree; const char* x = "REAL"; };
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
    {"A + B .LT. C * D", "(lt (+ A B) (* C D))", "LOGICAL"},
    {"A .LT. -B", "(lt A (neg B))", "LOGICAL"},
    {"S // T .EQ. U", "(eq (// S T) U)", "LOGICAL"},
    {"S // T // U", "(// (// S T) U)", "CHARACTER*9"},
    {".NOT. L .AND. M", "(and (not L) M)", "LOGICAL"},
    {".NOT. A .EQ. B", "(not (eq A B))", "LOGICAL"},
    {"L .AND. M .OR. N", "(or (and L M) N)", "LOGICAL"},
    {"L .OR. M .AND. N", "(or L (and M N))", "LOGICAL"},
    {"L .AND. .NOT. M", "(and L (not M))", "LOGICAL"},
    {"L .EQV. M .OR. N", "(eqv L (or M N))", "LOGICAL"},
    {"L .NEQV. M .EQV. N", "(eqv (neqv L M) N)", "LOGICAL"},
    {"A .GE. B .OR. C .NE. D", "(or (ge A B) (ne C D))", "LOGICAL"},
    {"L .AND. B + C .GT. D .OR. M", "(or (and L (gt (+ B C) D)) M)", "LOGICAL"},
    {"A ** -B * C", "(* (** A (neg B)) C)"},
    {"A * -B + C", "(+ (* A (neg B)) C)"},
  };
  for (const Case& c : cases)
    EXPECT_EQ(sexpr(parse_expr(c.expr, {"LOGICAL L, M, N",
                                        "CHARACTER*3 S, T, U"}, c.x)),
              c.tree)
        << c.expr;
  // + and - bind tighter than //, which no valid expression shows
  EXPECT_EQ(error_of(source({"X = A + B // 'C'", "END"})),
            "line 1: operands of operator '//' are REAL/CHARACTER*1");
  EXPECT_EQ(error_of(source({"X = 'A' // B - C", "END"})),
            "line 1: operands of operator '//' are CHARACTER*1/REAL");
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
  EXPECT_EQ(sexpr(parse_expr("(A .LT. B) .EQV. (B .LT. C)", {}, "LOGICAL")),
            "(eqv (lt A B) (lt B C))");
}

// ANSI X3.9-1978 6.4; messages follow gfortran -std=legacy, which rejects
// the g77 bitwise INTEGER form (only -fdec accepts it).
TEST_F(ParserTest, LogicalOperatorsRequireLogicalOperands) {
  struct Case { const char* decl; const char* stmt; const char* error; };
  const Case cases[] = {
    {"INTEGER I, J", "L = I .AND. J",
     "line 3: operands of logical operator '.AND.' are INTEGER/INTEGER"},
    {"INTEGER I", "L = I .OR. L",
     "line 3: operands of logical operator '.OR.' are INTEGER/LOGICAL"},
    {"INTEGER I", "L = L .EQV. I",
     "line 3: operands of logical operator '.EQV.' are LOGICAL/INTEGER"},
    {"DOUBLE PRECISION D", "L = D .NEQV. (1.0, 2.0)",
     "line 3: operands of logical operator '.NEQV.' are "
     "DOUBLE PRECISION/COMPLEX"},
    {"CHARACTER*4 C", "L = C .EQV. 'AB'",
     "line 3: operands of logical operator '.EQV.' are "
     "CHARACTER*4/CHARACTER*2"},
    {"LOGICAL M", "L = 1H1 .NEQV. M",
     "line 3: operands of logical operator '.NEQV.' are HOLLERITH/LOGICAL"},
    // implicit REAL
    {"LOGICAL M", "L = X .AND. M",
     "line 3: operands of logical operator '.AND.' are REAL/LOGICAL"},
    {"INTEGER*2 I2", "L = .NOT. I2",
     "line 3: operand of logical operator '.NOT.' is INTEGER*2"},
    {"INTEGER I", "L = .NOT. (I + 1)",
     "line 3: operand of logical operator '.NOT.' is INTEGER"},
    {"LOGICAL F", "L = F(1) .AND. G(2)",
     "line 3: operands of logical operator '.AND.' are LOGICAL/REAL"},
    {"INTEGER G", "L = L .AND. G(2)",
     "line 3: operands of logical operator '.AND.' are LOGICAL/INTEGER"},
  };
  for (const Case& c : cases)
    EXPECT_EQ(error_of(source({"LOGICAL L", c.decl, c.stmt, "END"})),
              c.error) << c.stmt;
}

TEST_F(ParserTest, LogicalOperandsCheckedInEveryContext) {
  const std::string and_int =
      "operands of logical operator '.AND.' are INTEGER/INTEGER";
  // PARAMETER, statement function, DATA implied DO, I/O list, IF condition
  EXPECT_EQ(error_of(source({"INTEGER K", "PARAMETER (K = 3 .AND. 5)",
                             "END"})),
            "line 2: " + and_int);
  EXPECT_EQ(error_of(source({"LOGICAL SF", "SF(I) = I .AND. 1", "END"})),
            "line 2: " + and_int);
  EXPECT_EQ(error_of(source({"LOGICAL L(3)",
                             "DATA (L(I), I = 1, 3 .AND. 1) /3*.TRUE./",
                             "END"})),
            "line 2: " + and_int);
  EXPECT_EQ(error_of(source({"LOGICAL L", "PRINT *, 1 .AND. L", "END"})),
            "line 2: operands of logical operator '.AND.' are "
            "INTEGER/LOGICAL");
  EXPECT_EQ(error_of(source({"LOGICAL L", "IF (L .AND. 1) STOP", "END"})),
            "line 2: operands of logical operator '.AND.' are "
            "LOGICAL/INTEGER");
  // the error names the operator's line in a continued statement
  EXPECT_EQ(error_of(source({"INTEGER I, J", "LOGICAL L", "L = I"}) +
                     "     + .AND. J\n      END\n"),
            "line 4: " + and_int);
}

TEST_F(ParserTest, LogicalOperandsStillValid) {
  const std::initializer_list<std::string> decls = {
    "INTEGER I, J", "LOGICAL*1 L1", "LOGICAL*8 L8", "LOGICAL L, F",
  };
  struct Case { const char* expr; TY type; std::size_t size; };
  const Case cases[] = {
    {"L1 .AND. L8", TY::LOGICAL, 8},
    {"I .LT. J .AND. J .GT. 0", TY::LOGICAL, 4},
    {".NOT. I .EQ. J", TY::LOGICAL, 4},
    {"F(1) .OR. L1", TY::LOGICAL, 4},
    {"(I .LT. J) .NEQV. L", TY::LOGICAL, 4},
    // an operand of unknown type is not reported
    {"TRANSFER(I, L) .AND. L", TY::UNKNOWN, 0},
    {".NOT. TRANSFER(I, L)", TY::UNKNOWN, 0},
  };
  for (const Case& c : cases) {
    FunType t = expr_type(parse_expr(c.expr, decls, target(c.type)));
    EXPECT_EQ(t.type, c.type) << c.expr;
    if (c.type != TY::UNKNOWN) EXPECT_EQ(t.size, c.size) << c.expr;
  }
  EXPECT_EQ(error_of(source({"LOGICAL M", "PARAMETER (M = .TRUE. .AND. "
                             ".NOT. .FALSE.)", "END"})),
            "");
}

// ============================================================
// Bug: lexer-blank-followups (type gaps seen while probing)
// ============================================================

// gfortran -std=legacy rejects a Hollerith operand of any relational
// operator, whatever the other operand: "Operands of comparison operator
// '.eq.' at (1) are CHARACTER(2)/HOLLERITH"
TEST_F(ParserTest, HollerithIsNoRelationalOperand) {
  const std::string decls = source({
    "CHARACTER*2 C", "LOGICAL L", "DOUBLE PRECISION D", "COMPLEX Z",
  });
  struct Case { const char* expr; const char* error; };
  const Case cases[] = {
    {"C .EQ. 2HAB", "'.EQ.' are CHARACTER*2/HOLLERITH"},
    {"C .NE. 2HAB", "'.NE.' are CHARACTER*2/HOLLERITH"},
    {"C .LT. 2HAB", "'.LT.' are CHARACTER*2/HOLLERITH"},
    {"C .LE. 2HAB", "'.LE.' are CHARACTER*2/HOLLERITH"},
    {"C .GT. 2HAB", "'.GT.' are CHARACTER*2/HOLLERITH"},
    {"C .GE. 2HAB", "'.GE.' are CHARACTER*2/HOLLERITH"},
    {"2HAB .EQ. C", "'.EQ.' are HOLLERITH/CHARACTER*2"},
    {"'AB' .LT. 2HAB", "'.LT.' are CHARACTER*2/HOLLERITH"},
    {"C(1:1) .EQ. 1HA", "'.EQ.' are CHARACTER*1/HOLLERITH"},
    {"I .EQ. 2HAB", "'.EQ.' are INTEGER/HOLLERITH"},
    {"2HAB .GT. X", "'.GT.' are HOLLERITH/REAL"},
    {"D .EQ. 2HAB", "'.EQ.' are DOUBLE PRECISION/HOLLERITH"},
    {"Z .NE. 2HAB", "'.NE.' are COMPLEX/HOLLERITH"},
    {"L .EQ. 2HAB", "'.EQ.' are LOGICAL/HOLLERITH"},
    {"2HAB .EQ. 2HAB", "'.EQ.' are HOLLERITH/HOLLERITH"},
  };
  for (const Case& c : cases)
    EXPECT_EQ(error_of(decls + source({std::string("L = ") + c.expr})),
              std::string("line 5: operands of comparison operator ") +
              c.error)
        << c.expr;
  // still valid: CHARACTER with CHARACTER, a Hollerith elsewhere
  EXPECT_EQ(error_of(decls + source({"L = C .EQ. 'AB'", "C = 2HAB",
                                     "END"})),
            "");
}

// gfortran -std=legacy: "Operands of binary numeric operator '+' at (1) are
// HOLLERITH/INTEGER(4)", "Operands of string concatenation operator at (1)
// are HOLLERITH/HOLLERITH", "Operand of unary numeric operator '-'".
TEST_F(ParserTest, HollerithIsNoArithmeticOperand) {
  struct Case { const char* stmt; const char* error; };
  const Case cases[] = {
    {"I = 2HAB + 1", "operands of operator '+' are HOLLERITH/INTEGER"},
    {"I = 1 - 2HAB", "operands of operator '-' are INTEGER/HOLLERITH"},
    {"X = 1D0 * (2HAB)",
     "operands of operator '*' are DOUBLE PRECISION/HOLLERITH"},
    {"I = 2HAB / 2HAB", "operands of operator '/' are HOLLERITH/HOLLERITH"},
    {"I = 2 ** 2HAB", "operands of operator '**' are INTEGER/HOLLERITH"},
    {"I = 2HAB ** 2", "operands of operator '**' are HOLLERITH/INTEGER"},
    {"I = -2HAB", "operand of unary operator '-' is HOLLERITH"},
    {"I = 2 * +2HAB", "operand of unary operator '+' is HOLLERITH"},
    {"X = 'AB' // 2HCD",
     "operands of operator '//' are CHARACTER*2/HOLLERITH"},
    {"CALL S(2HAB // 1)", "operands of operator '//' are HOLLERITH/INTEGER"},
    {"F(X) = X + 2HAB", "operands of operator '+' are REAL/HOLLERITH"},
    {"PARAMETER (I = 2HAB + 1)",
     "operands of operator '+' are HOLLERITH/INTEGER"},
    {"IF (X .GT. 1) PRINT *, 2HAB * 3",
     "operands of operator '*' are HOLLERITH/INTEGER"},
  };
  for (const Case& c : cases)
    EXPECT_EQ(error_of(source({c.stmt, "END"})),
              std::string("line 1: ") + c.error) << c.stmt;
  EXPECT_EQ(error_of(source({"PARAMETER (I = (2HAB))", "J = I + 1",
                             "CALL S((2HAB), 3HA+B)", "X = 4H-*+/",
                             "PRINT *, 2HAB", "END"})), "");
}

// gfortran -std=legacy: "Cannot convert LOGICAL(4) to REAL(4)"; INTEGER and
// LOGICAL convert to each other and to all numeric types (INTEGER only), a
// Hollerith constant to any type, CHARACTER only to CHARACTER.
TEST_F(ParserTest, AssignmentConversions) {
  const std::string decls = source({
    "CHARACTER*2 C", "LOGICAL L", "LOGICAL*1 L1", "INTEGER*2 I2",
    "DOUBLE PRECISION D", "COMPLEX Z",
  });
  struct Case { const char* stmt; const char* error; };
  const Case errors[] = {
    {"X = 1 .EQ. 2", "LOGICAL to REAL"},
    {"D = L", "LOGICAL to DOUBLE PRECISION"},
    {"Z = L1", "LOGICAL*1 to COMPLEX"},
    {"L = 1.0", "REAL to LOGICAL"},
    {"L = D", "DOUBLE PRECISION to LOGICAL"},
    {"L1 = Z", "COMPLEX to LOGICAL*1"},
    {"C = 1", "INTEGER to CHARACTER*2"},
    {"C(1:1) = 1", "INTEGER to CHARACTER*1"},
    {"I = 'A'", "CHARACTER*1 to INTEGER"},
    {"X = C // 'A'", "CHARACTER*3 to REAL"},
    {"D = 'AB'", "CHARACTER*2 to DOUBLE PRECISION"},
    {"Z = C", "CHARACTER*2 to COMPLEX"},
    {"L = 'A'", "CHARACTER*1 to LOGICAL"},
    {"C = .TRUE.", "LOGICAL to CHARACTER*2"},
  };
  for (const Case& c : errors)
    EXPECT_EQ(error_of(decls + source({c.stmt})),
              std::string("line 7: cannot convert ") + c.error)
        << c.stmt;
  EXPECT_EQ(error_of(decls + source({
                "I = .TRUE.", "I2 = L1", "L = 1", "L1 = I2 + 1", "L = L1",
                "I = Z", "X = I2", "Z = D", "I = 2HAB", "X = 2HAB",
                "L = 2HAB", "C = 2HAB", "Z = 2HAB", "D = 2HAB", "C = C(1:1)",
                "END"})),
            "");
  // values of unknown type stay silent
  EXPECT_EQ(error_of(decls + source({"X = TRANSFER(I, X)", "END"})), "");
}

// ============================================================
// parser-type-followups (gfortran -std=legacy probes)
// ============================================================

// Numeric operands compare with each other, COMPLEX only by .EQ. and .NE.
// ("COMPLEX quantities cannot be compared at (1)"); CHARACTER with
// CHARACTER; LOGICALs not at all ("Logicals at (1) must be compared with
// .eqv. instead of .eq.", .neqv. for every other operator); any other pair
// is "Operands of comparison operator '.eq.' at (1) are
// CHARACTER(2)/INTEGER(4)".
TEST_F(ParserTest, RelationalOperandTypes) {
  const std::string decls = source({
    "CHARACTER*2 C", "LOGICAL L, M", "LOGICAL*1 L1", "INTEGER*2 I2",
    "DOUBLE PRECISION D", "COMPLEX Z",
  });
  struct Case { const char* expr; const char* error; };
  const Case cases[] = {
    {"C .EQ. 1", "operands of comparison operator '.EQ.' are "
                 "CHARACTER*2/INTEGER"},
    {"1 .EQ. C", "operands of comparison operator '.EQ.' are "
                 "INTEGER/CHARACTER*2"},
    {"C .LT. 1.0", "operands of comparison operator '.LT.' are "
                   "CHARACTER*2/REAL"},
    {"I2 .NE. C(1:1)", "operands of comparison operator '.NE.' are "
                       "INTEGER*2/CHARACTER*1"},
    {"C .EQ. L", "operands of comparison operator '.EQ.' are "
                 "CHARACTER*2/LOGICAL"},
    {"C .GE. Z", "operands of comparison operator '.GE.' are "
                 "CHARACTER*2/COMPLEX"},
    {"L .LT. 1", "operands of comparison operator '.LT.' are "
                 "LOGICAL/INTEGER"},
    {"L .EQ. 1", "operands of comparison operator '.EQ.' are "
                 "LOGICAL/INTEGER"},
    {"D .GT. L1", "operands of comparison operator '.GT.' are "
                  "DOUBLE PRECISION/LOGICAL*1"},
    {"L .EQ. Z", "operands of comparison operator '.EQ.' are "
                 "LOGICAL/COMPLEX"},
    {"L .EQ. M", "LOGICAL operands must be compared with .EQV. instead of "
                 ".EQ."},
    {"L .NE. .TRUE.", "LOGICAL operands must be compared with .NEQV. "
                      "instead of .NE."},
    {"L1 .LT. M", "LOGICAL operands must be compared with .NEQV. instead "
                  "of .LT."},
    {"(X .LT. 1) .EQ. (X .GT. 2)", "LOGICAL operands must be compared "
                                   "with .EQV. instead of .EQ."},
    {"Z .LT. 1", "COMPLEX operands cannot be compared with .LT."},
    {"2.0 .GE. Z", "COMPLEX operands cannot be compared with .GE."},
    {"D .LE. Z", "COMPLEX operands cannot be compared with .LE."},
  };
  for (const Case& c : cases)
    EXPECT_EQ(error_of(decls + source({std::string("L = ") + c.expr})),
              std::string("line 7: ") + c.error)
        << c.expr;
  EXPECT_EQ(error_of(decls + source({
                "L = C .LT. 'AB'", "L = C(1:1) .GE. C", "L = Z .EQ. 1",
                "L = Z .NE. D", "L = I2 .LT. D", "L = X .GT. 1",
                "L = L .EQV. M", "END"})),
            "");
  // operands of unknown type stay silent
  EXPECT_EQ(error_of(decls + source({"L = TRANSFER(I, C) .EQ. C", "END"})),
            "");
}

// gfortran -std=legacy converts a statement function value to its type as
// in an assignment: "Cannot convert LOGICAL(4) to REAL(4)".
TEST_F(ParserTest, StatementFunctionConversions) {
  struct Case { std::vector<std::string> lines; const char* error; };
  const std::vector<Case> cases = {
    {{"REAL F", "F(X) = .TRUE."}, "line 2: cannot convert LOGICAL to REAL"},
    {{"LOGICAL L", "F(L) = L"}, "line 2: cannot convert LOGICAL to REAL"},
    {{"CHARACTER*2 C", "C(X) = 1"},
     "line 2: cannot convert INTEGER to CHARACTER*2"},
    {{"INTEGER F", "F(X) = 'AB'"},
     "line 2: cannot convert CHARACTER*2 to INTEGER"},
    {{"DOUBLE PRECISION F", "LOGICAL*1 L", "F(L) = L"},
     "line 3: cannot convert LOGICAL*1 to DOUBLE PRECISION"},
  };
  for (const Case& c : cases) {
    std::string text;
    for (const std::string& line : c.lines) text += source({line});
    EXPECT_EQ(error_of(text + source({"END"})), c.error) << text;
  }
  EXPECT_EQ(error_of(source({"LOGICAL F", "CHARACTER*4 G", "F(I) = I",
                             "H(X) = 2HAB", "G(X) = 'AB'", "K(X) = X",
                             "END"})),
            "");
}

// A statement function reference passes as many arguments as it has
// dummies, each of the dummy's type and kind (gfortran: "Type mismatch in
// argument 'x' at (1); passed INTEGER(4) to REAL(4)", "Missing actual
// argument for argument 'y'", "More actual than formal arguments"); a
// Hollerith constant fits any dummy, CHARACTER of any length a CHARACTER
// one (a shorter one is a gfortran warning).
TEST_F(ParserTest, StatementFunctionArguments) {
  const std::string decls = source({
    "LOGICAL L, M", "LOGICAL*1 L1", "INTEGER*2 I2", "CHARACTER*4 C",
    "F(X) = X + 1", "G(X, Y) = X + Y", "N(I) = I", "L(M) = M",
    "K(C) = 1", "M1(L1) = 1",
  });
  struct Case { const char* stmt; const char* error; };
  const Case cases[] = {
    {"Y = F(1)", "type mismatch in argument 'X' of statement function 'F': "
                 "passed INTEGER to REAL"},
    {"Y = F(1.0D0)", "type mismatch in argument 'X' of statement function "
                     "'F': passed DOUBLE PRECISION to REAL"},
    {"Y = F(.TRUE.)", "type mismatch in argument 'X' of statement function "
                      "'F': passed LOGICAL to REAL"},
    {"Y = F('AB')", "type mismatch in argument 'X' of statement function "
                    "'F': passed CHARACTER*2 to REAL"},
    {"Y = N(I2)", "type mismatch in argument 'I' of statement function "
                  "'N': passed INTEGER*2 to INTEGER"},
    {"Y = M1(.TRUE.)", "type mismatch in argument 'L1' of statement "
                       "function 'M1': passed LOGICAL to LOGICAL*1"},
    {"Y = K(1)", "type mismatch in argument 'C' of statement function "
                 "'K': passed INTEGER to CHARACTER*4"},
    {"Y = G(1.0)", "missing actual argument for argument 'Y' of statement "
                   "function 'G'"},
    {"Y = F()", "missing actual argument for argument 'X' of statement "
                "function 'F'"},
    {"Y = F(1.0, 2.0)", "more actual than formal arguments in reference to "
                        "statement function 'F'"},
    {"H(Z) = F(Z) + F(I)", "type mismatch in argument 'X' of statement "
                           "function 'F': passed INTEGER to REAL"},
  };
  for (const Case& c : cases)
    EXPECT_EQ(error_of(decls + source({c.stmt})),
              std::string("line 11: ") + c.error)
        << c.stmt;
  EXPECT_EQ(error_of(decls + source({
                "Y = F(2.0) + G(X, F(X)) + N(3) + K('AB') + K('ABCDEF')",
                "Y = F(2HAB) + N(4HABCD)", "IF (L(X .GT. 1)) STOP",
                "Y = M1(L1) + F(Q) + F(Y + X)", "END"})),
            "");
  // gfortran: "Rank mismatch in argument 'x' at (1) (scalar and rank-1)"
  EXPECT_EQ(error_of(source({"DIMENSION A(3)", "F(X) = X", "R = F(A)",
                             "END"})),
            "line 3: rank mismatch in argument 'X' of statement function "
            "'F': passed the array 'A' to a scalar");
  EXPECT_EQ(error_of(source({"DIMENSION A(3)", "F(X) = X", "R = F(A(1))",
                             "END"})),
            "");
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
    const ASTNode* e = parse_expr(c.expr, {}, target(c.type));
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
    {".NOT. L", TY::LOGICAL},
    {"C // C", TY::CHARACTER},
    {"C(1:2)", TY::CHARACTER},
    {"KFUN(R)", TY::INTEGER},
    {"AFUN(R)", TY::REAL},
    {"TRANSFER(I, R) + I", TY::UNKNOWN},
    {"-TRANSFER(I, R)", TY::UNKNOWN},
    {"C // TRANSFER(I, C)", TY::UNKNOWN},
    {"DBLE(I)", TY::DOUBLE},
    {"CMPLX(R, R)", TY::COMPLEX},
    {"CHAR(65)", TY::CHARACTER},
    {"ICHAR(C(1:1))", TY::INTEGER},
    {"LGE(C, C)", TY::LOGICAL},
    {"REAL(I)", TY::REAL},
    {"DINT(D)", TY::DOUBLE},
    {"CABS(Z)", TY::REAL},
    {"AIMAG(Z)", TY::REAL},
    // generic intrinsics take their arguments' type
    {"ABS(I)", TY::INTEGER},
    {"MOD(I, J)", TY::INTEGER},
    {"AINT(R)", TY::REAL},
  };
  for (const Case& c : cases)
    EXPECT_EQ(expr_type(parse_expr(c.expr, decls, target(c.type))).type,
              c.type)
        << c.expr;
  EXPECT_EQ(
      expr_type(parse_expr("C // C // 'AB'", decls, "CHARACTER*64")).size,
      8u);
}

// Every known operand of + - * / ** and a sign is numeric, every one of //
// CHARACTER (gfortran -std=legacy: "Operands of binary numeric operator '+'
// at (1) are CHARACTER(2)/INTEGER(4)").
TEST_F(ParserTest, ArithmeticAndConcatenationOperands) {
  const std::string decls = source({
    "LOGICAL L", "CHARACTER*4 C", "COMPLEX Z", "DOUBLE PRECISION D",
  });
  struct Case { const char* stmt; const char* error; };
  const Case cases[] = {
    {"I = 'AB' + 1", "operands of operator '+' are CHARACTER*2/INTEGER"},
    {"I = .TRUE. + 1", "operands of operator '+' are LOGICAL/INTEGER"},
    {"X = D * L", "operands of operator '*' are DOUBLE PRECISION/LOGICAL"},
    {"X = L - L", "operands of operator '-' are LOGICAL/LOGICAL"},
    {"X = Z / C", "operands of operator '/' are COMPLEX/CHARACTER*4"},
    {"X = 2 ** L", "operands of operator '**' are INTEGER/LOGICAL"},
    {"I = -'AB'", "operand of unary operator '-' is CHARACTER*2"},
    {"I = +L", "operand of unary operator '+' is LOGICAL"},
    {"C = 1 // 2", "operands of operator '//' are INTEGER/INTEGER"},
    {"C = 'A' // 2", "operands of operator '//' are CHARACTER*1/INTEGER"},
    {"C = L // C", "operands of operator '//' are LOGICAL/CHARACTER*4"},
    {"C = C // IAND(1, 2)",
     "operands of operator '//' are CHARACTER*4/INTEGER"},
    {"X = TRIM(C) + 1",
     "operands of operator '+' are CHARACTER*(*)/INTEGER"},
    {"X = 1 + BTEST(I, 2)", "operands of operator '+' are INTEGER/LOGICAL"},
    // the other operand is named even if its type is unknown
    {"X = TRANSFER(1, 2) + L",
     "operands of operator '+' are UNKNOWN/LOGICAL"},
  };
  for (const Case& c : cases)
    EXPECT_EQ(error_of(decls + source({c.stmt, "END"})),
              std::string("line 5: ") + c.error) << c.stmt;
  EXPECT_EQ(error_of(decls + source({
                "C = C // TRIM(C)", "C = TRIM(C) // ADJUSTL(C) // ACHAR(65)",
                "X = -Z * D ** 2 + 1", "X = IAND(1, 2) + DERF(1D0)",
                "X = MAXVAL(TRANSFER(1, 2)) + 1", "C = C(1:2) // CHAR(65)",
                "END"})),
            "");
}

// gfortran ignores a type statement for an intrinsic name.
TEST_F(ParserTest, DeclaredTypeDoesNotChangeIntrinsicType) {
  EXPECT_EQ(expr_type(parse_expr("DBLE(1)", {"INTEGER DBLE"})).type,
            TY::DOUBLE);
  EXPECT_EQ(expr_type(parse_expr("ABS(-1.5)", {"INTEGER ABS"})).type,
            TY::REAL);
  EXPECT_EQ(expr_type(parse_expr("IABS(-3)", {"REAL IABS"})).type,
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
  const std::string chr = "CHARACTER*64";
  EXPECT_EQ(sexpr(parse_expr("S(1:3)", decls, chr)), "S{1:3}");
  EXPECT_EQ(sexpr(parse_expr("S(:3)", decls, chr)), "S{_:3}");
  EXPECT_EQ(sexpr(parse_expr("S(I+1:)", decls, chr)), "S{(+ I 1):_}");
  EXPECT_EQ(sexpr(parse_expr("S(:)", decls, chr)), "S{_:_}");
  EXPECT_EQ(sexpr(parse_expr("T(2)(1:4)", decls, chr)), "T[2]{1:4}");
  EXPECT_EQ(sexpr(parse_expr("T(2)", decls, chr)), "T[2]");
  auto tu = parse(source({"CHARACTER*8 S, T(5)", "S(2:3) = 'AB'",
                          "T(1)(:2) = S", "END"}));
  const CmpStmt& b = body(*tu);
  EXPECT_EQ(sexpr(dynamic_cast<Assign*>(b.stmts[2])->variable), "S{2:3}");
  EXPECT_EQ(sexpr(dynamic_cast<Assign*>(b.stmts[3])->variable), "T[1]{_:2}");
}

TEST_F(ParserTest, ArraySections) {
  const std::initializer_list<std::string> decls = {
    "CHARACTER*8 S, T(5)", "REAL A(9), M(3,4)",
  };
  const std::string chr = "CHARACTER*64";
  EXPECT_EQ(sexpr(parse_expr("A(:)", decls)), "A[_:_:_]");
  EXPECT_EQ(sexpr(parse_expr("A(2:)", decls)), "A[2:_:_]");
  EXPECT_EQ(sexpr(parse_expr("A(:I+1)", decls)), "A[_:(+ I 1):_]");
  EXPECT_EQ(sexpr(parse_expr("A(::2)", decls)), "A[_:_:2]");
  EXPECT_EQ(sexpr(parse_expr("A(9:1:-1)", decls)), "A[9:1:(neg 1)]");
  EXPECT_EQ(sexpr(parse_expr("M(I, :3)", decls)), "M[I,_:3:_]");
  EXPECT_EQ(sexpr(parse_expr("M(A(1):, ::K)*2", decls)),
            "(* M[A[1]:_:_,_:_:K] 2)");
  EXPECT_EQ(sexpr(parse_expr("T(:)", decls, chr)), "T[_:_:_]");
  EXPECT_EQ(sexpr(parse_expr("T(2:4)(1:4)", decls, chr)), "T[2:4:_]{1:4}");
  // of a scalar or an element they stay substrings
  EXPECT_EQ(sexpr(parse_expr("S(:)", decls, chr)), "S{_:_}");
  EXPECT_EQ(sexpr(parse_expr("T(2)(:)", decls, chr)), "T[2]{_:_}");
}

TEST_F(ParserTest, SubstringOfNonCharacterThrows) {
  EXPECT_EQ(error_of(source({"X = Y(1:2)", "END"})),
            "line 1: substring of a non-CHARACTER value");
}

TEST_F(ParserTest, SyntaxErrorsCarryLineNumbers) {
  std::string err = error_of(source({"PROGRAM P", "X = 1", "Y = (2 + ",
                                     "END"}));
  EXPECT_EQ(err, "line 3: unexpected end of statement");
  err = error_of(source({"X = 1 Y", "END"}));
  EXPECT_EQ(err, "line 1: unexpected 'Y'");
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
  EXPECT_NE(text.find("Substring { rtype=CHARACTER*2 }"),
            std::string::npos);
}

TEST_F(ParserTest, DebugPrinterShowsSections) {
  auto tu = parse(source({"REAL M(3,4)", "M(2,1::K) = M(1,:)", "END"}));
  std::ostringstream out;
  ASTPrinter().print(out, tu.get());
  std::string text = out.str();
  std::string words;
  std::istringstream in(text.substr(text.find("Assign")));
  for (std::string word; in >> word;) words += word + " ";
  EXPECT_NE(words.find("IndexList Lit { type=INTEGER, value=\"2\" } Triplet "
                       "first: Lit { type=INTEGER, value=\"1\" } step: Var { "
                       "name=\"K\", type=INTEGER }"),
            std::string::npos) << text;
}

// ============================================================
// Deep nesting (ADR-045): no input overflows the stack
// ============================================================

// The tree is freed with a worklist: 300000 nested DO WHILE loops (built
// directly, parsing them would take seconds in a Debug build) and a sum of
// 300000 terms overflowed the stack in the recursive destructors.
TEST(AstTeardownTest, DeepTreesAreFreedWithoutRecursion) {
  auto root = std::make_unique<TransUnit>();
  auto* prog = new Prog("P", CmpStmt());
  root->units.push_back(prog);
  CmpStmt* body = &prog->body;
  for (int i = 0; i < 300000; ++i) {
    auto* loop = new DoWhile(new Lit(FunType(TY::LOGICAL), ".TRUE."),
                             kInvalidLabel);
    body->stmts.push_back(loop);
    body = &loop->body;
  }
  ASTNode* sum = new Lit(FunType(TY::INTEGER), "1");
  for (int i = 0; i < 300000; ++i)
    sum = new BinaryOp(BOP::ADD, sum, new Lit(FunType(TY::INTEGER), "1"),
                       FunType(TY::INTEGER));
  body->stmts.push_back(new Assign(new Var("X", FunType(TY::INTEGER)), sum));
  // an IF block nest, and a power tower nested to the right
  auto* outer = new If(new Lit(FunType(TY::LOGICAL), ".TRUE."));
  prog->body.stmts.push_back(outer);
  CmpStmt* block = &outer->blocks[0];
  for (int i = 0; i < 300000; ++i) {
    auto* inner = new If(new Lit(FunType(TY::LOGICAL), ".TRUE."));
    block->stmts.push_back(inner);
    block = &inner->blocks[0];
  }
  ASTNode* tower = new Lit(FunType(TY::INTEGER), "1");
  for (int i = 0; i < 300000; ++i)
    tower = new BinaryOp(BOP::POW, new Lit(FunType(TY::INTEGER), "1"), tower,
                         FunType(TY::INTEGER));
  block->stmts.push_back(new Assign(new Var("X", FunType(TY::INTEGER)),
                                    tower));
  root.reset();
  SUCCEED();
}

// The printer keeps its work on a stack, and lines deeper than 100 levels
// are indented as at level 100 with their depth in brackets: 20000 nested
// DO WHILE loops, or DO loops sharing a terminal, crashed after 30-60 s of
// output that grew with the square of the depth.
TEST_F(ParserTest, DeepStatementNestsPrintLinearly) {
  const int n = 20000;
  std::string text = "      LOGICAL L\n" +
                     repeated("      DO WHILE (L)\n", n) + "      X = 1\n" +
                     repeated("      END DO\n", n);
  for (int i = 0; i < n; ++i)
    text += "      DO 10 I" + std::to_string(i) + " = 1, 2\n";
  text += "   10 CONTINUE\n      END\n";
  mTree = parse(text);
  CountingBuf buf;
  std::ostream out(&buf);
  ASTPrinter().print(out, mTree.get());
  // TransUnit, Prog, CmpStmt [ ]; Decl; per DO WHILE: DoWhile,
  // condition:, Var, body:, CmpStmt [ ]; the assignment's 5 lines; per DO:
  // Do, variable:, Var, first:, Lit, last:, Lit, body:, CmpStmt [ ];
  // Continue
  EXPECT_EQ(buf.lines, 5u + 6u * n + 5u + 10u * n + 1u);
  EXPECT_LT(buf.bytes, 300u * buf.lines);
  EXPECT_EQ(buf.last_line, "    ]");
  std::ostringstream shallow;
  ASTPrinter().print(shallow, parse(source({
    "DO WHILE (.TRUE.)", "DO WHILE (.TRUE.)", "END DO", "END DO", "END",
  })).get());
  EXPECT_EQ(shallow.str(),
            "TransUnit\n"
            "  Prog { name=\"\" }\n"
            "    CmpStmt [\n"
            "      DoWhile\n"
            "        condition:\n"
            "          Lit { type=LOGICAL, value=\".TRUE.\" }\n"
            "        body:\n"
            "          CmpStmt [\n"
            "            DoWhile\n"
            "              condition:\n"
            "                Lit { type=LOGICAL, value=\".TRUE.\" }\n"
            "              body:\n"
            "                CmpStmt [\n"
            "                ]\n"
            "          ]\n"
            "    ]\n");
  // 34 nested loops: the first lines past depth 100
  std::ostringstream deep;
  ASTPrinter().print(deep, parse(repeated("      DO WHILE (.TRUE.)\n", 34) +
                                 repeated("      END DO\n", 34) +
                                 "      END\n").get());
  std::string blanks(200, ' ');
  EXPECT_NE(deep.str().find("\n" + blanks + "body:\n" + blanks +
                            "[101] CmpStmt [\n" + blanks + "[102] DoWhile\n" +
                            blanks + "[103] condition:\n"),
            std::string::npos);
}

// Chains of binary operations nest to the left as deep as they are long;
// the parser builds them in a loop, and folding, the checks, the printer
// and the destructors follow them in a loop too.
TEST_F(ParserTest, LongOperatorChains) {
  const int n = 20000;
  mTree = parse("      LOGICAL L\n" +
                continued("PARAMETER (N = 1" + repeated("+1", n) + ")") +
                continued("X = 1.0" + repeated("/1.0", n)) +
                continued("L = .TRUE." + repeated(".AND..TRUE.", n / 10)) +
                continued("WRITE (6, '(I5'" + repeated("//',I5'", n / 10) +
                          "//')') 1") +
                "      END\n");
  const CmpStmt& stmts = body(*mTree);
  EXPECT_EQ(dynamic_cast<const Param*>(stmts.stmts.at(1))->int_value,
            n + 1);
  const auto* write = dynamic_cast<const Write*>(stmts.stmts.back());
  ASSERT_NE(write, nullptr);
  ASSERT_NE(write->format, nullptr);
  EXPECT_EQ(write->format->items.size(), n / 10 + 1u);
  CountingBuf buf;
  std::ostream out(&buf);
  ASTPrinter().print(out, mTree.get());
  EXPECT_GT(buf.lines, 5u * n);
  EXPECT_EQ(error_of(continued("X = 1.0" + repeated("+1.0", n) + "/0.0") +
                     "      END\n"),
            "line 1: division by zero in a constant expression");
  expect_linear_parse([](int m) {
    return continued("PARAMETER (N = 1" + repeated("+1", m) + ")") +
           "      END\n";
  }, 5000);
}

// Parenthesized expressions, arguments, subscripts, signs and exponents
// after an operator, and implied DO lists nest through the parser's
// recursion: past Parser::MAX_NESTING levels inside a statement's
// expression it reports an error; 5000 levels overflowed the stack.
TEST_F(ParserTest, NestingPastTheLimitIsAnError) {
  const int max = Parser::MAX_NESTING;
  ASSERT_EQ(max, 512);
  // "line L" for the token at index pos of the statement in line 2
  auto line_of = [](std::size_t pos) {
    return "line " + std::to_string(2 + pos / 60) + ": ";
  };
  auto parens = [](int k) {
    return "X = " + repeated("(", k) + "1" + repeated(")", k);
  };
  EXPECT_EQ(error_of("      PROGRAM P\n" + continued(parens(max)) +
                     "      END\n"), "");
  // the 1 after the parentheses is level 514
  EXPECT_EQ(error_of("      PROGRAM P\n" + continued(parens(max + 1)) +
                     "      END\n"),
            line_of(4 + max + 1) + "expression nested too deeply (limit 512)");
  EXPECT_EQ(error_of("      PROGRAM P\n" + continued(parens(50000)) +
                     "      END\n"),
            line_of(4 + max + 1) + "expression nested too deeply (limit 512)");
  // nested references fold through every level
  auto calls = [](int k) {
    return "PARAMETER (N = " + repeated("IABS(", k) + "7" +
           repeated(")", k) + ")";
  };
  mTree = parse("      PROGRAM P\n" + continued(calls(max)) + "      END\n");
  EXPECT_EQ(dynamic_cast<const Param*>(body(*mTree).stmts.at(0))->int_value,
            7);
  EXPECT_EQ(error_of("      PROGRAM P\n" + continued(calls(max + 1)) +
                     "      END\n"),
            line_of(15 + 5 * (max + 1)) +
            "expression nested too deeply (limit 512)");
  // array elements, a power tower, signs after operators
  EXPECT_EQ(error_of("      PROGRAM P\n      DIMENSION A(2)\n" +
                     continued("X = " + repeated("A(", 2 * max) + "1" +
                               repeated(")", 2 * max)) + "      END\n"),
            "line " + std::to_string(3 + (4 + 2 * (max + 1)) / 60) +
            ": expression nested too deeply (limit 512)");
  EXPECT_NE(error_of("      PROGRAM P\n" +
                     continued("X = 2" + repeated("**2", 50000)) +
                     "      END\n").find("expression nested too deeply"),
            std::string::npos);
  EXPECT_NE(error_of("      PROGRAM P\n" +
                     continued("X = 1" + repeated("*(-1", 50000) +
                               repeated(")", 50000)) +
                     "      END\n").find("expression nested too deeply"),
            std::string::npos);
  // an implied DO list counts as a level, its items' expressions too
  auto implied = [](int k) {
    std::string items = repeated("(", k) + "A(I)";
    for (int i = 0; i < k; ++i)
      items += ",I=1,2)";
    return "WRITE (6, *) " + items;
  };
  std::string decl = "      PROGRAM P\n      DIMENSION A(2)\n";
  // the subscript I of the item is a level too
  EXPECT_EQ(error_of(decl + continued(implied(max - 1)) + "      END\n"),
            "");
  EXPECT_EQ(error_of(decl + continued(implied(max + 1)) + "      END\n"),
            "line " + std::to_string(3 + (13 + max + 1) / 60) +
            ": expression nested too deeply (limit 512)");
  EXPECT_EQ(error_of(decl + continued(implied(max + 2)) + "      END\n"),
            "line " + std::to_string(3 + (13 + max + 1) / 60) +
            ": implied DO list nested too deeply (limit 512)");
  EXPECT_NE(error_of(decl + continued(implied(50000)) + "      END\n")
                .find("implied DO list nested too deeply (limit 512)"),
            std::string::npos);
  EXPECT_NE(error_of(decl + continued("DATA " + repeated("(", 2 * max) +
                                      "A(I0)" + repeated(",I0=1,2)", 2 * max) +
                                      " /2*1.0/") + "      END\n")
                .find("implied DO list nested too deeply (limit 512)"),
            std::string::npos);
}

// At the limit every way to nest folds, prints and frees within the stack;
// an expression nested deep in another one, both long operator chains.
TEST_F(ParserTest, DeepestExpressions) {
  const int max = Parser::MAX_NESTING;
  auto nest = [](const std::string& open, const std::string& inner,
                 const std::string& close, int k) {
    return repeated(open, k) + inner + repeated(close, k);
  };
  const std::string cases[] = {
    "X = " + nest("SIN(", "1.0", ")", max),
    "X = " + nest("1.0*-(", "1.0", ")", max / 2 - 1),
    "X = " + nest("A+1*(B-2*(", "1", "))", max / 4 - 1),
    "X = 1" + repeated("**1", max),
    "I = " + nest("NINT(REAL(", "1", "))", max / 2),
    "I = " + nest("ICHAR(CHAR(", "65", "))", max / 2),
    "I = " + nest("LEN(C(", "1", ":))", max / 2 - 1),
    "I = " + nest("SIZE(V,", "1", ")", max),
    "Z = " + nest("(1.0,1.0)/(", "(1.0,1.0)", ")", max - 1),
    "L = " + nest(".NOT.(", "L", ")", max - 1),
    "PARAMETER (Q = " + nest("SIN(", "1.0", ")", max) + ")",
    "PARAMETER (N = " + nest("NINT(REAL(", "1", "))", max / 2) + ")",
    "PARAMETER (Q = 1.0" + repeated("**1.0", max) + ")",
    "PARAMETER (N = " + nest("ICHAR(CHAR(", "65", "))", max / 2) + ")",
    "PARAMETER (N = " + nest("SIZE(V,", "1", ")", max) + ")",
    "DIMENSION W(" + nest("IABS(", "7", ")", max) + ")",
    "WRITE (6, " + nest("'('//(", "'I5'", ")//')'", max - 1) + ") 1",
  };
  for (const std::string& text : cases) {
    EXPECT_EQ(error_of("      LOGICAL L\n      COMPLEX Z\n"
                       "      CHARACTER*3 C\n      DIMENSION V(1)\n" +
                       continued(text) +
                       "      END\n"), "") << text.substr(0, 40);
    std::ostringstream out;
    ASTPrinter().print(out, mTree.get());
  }
}

// DIMENSION B(SIZE(A)), C(SIZE(B)), ...: a bound is folded once, when it is
// parsed (Parser::bound_value). Each folded all those before it again, once
// per reference, and a chain of 4000 arrays overflowed the stack. A chain of
// arrays dimensioned in reverse is folded in parts of MAX_BOUND_CHAIN levels,
// however long it is and however deep each bound.
TEST_F(ParserTest, ChainsOfArrayBounds) {
  auto chain = [](int n) {
    std::string text = "      DIMENSION A0(3)\n";
    for (int i = 1; i < n; ++i) {
      std::string size = "SIZE(A" + std::to_string(i - 1) + ")";
      text += "      DIMENSION A" + std::to_string(i) + "(" + size + "+" +
              size + "-3)\n";
    }
    return text + "      PARAMETER (N = SIZE(A" + std::to_string(n - 1) +
           "))\n      END\n";
  };
  expect_linear_parse(chain, 1000);
  EXPECT_EQ(dynamic_cast<const Param*>(body(*mTree).stmts.back())->int_value,
            3);
  auto reverse = [](int n) {
    std::string text = "      SUBROUTINE S(X)\n";
    for (int i = 1; i <= n; ++i) {
      std::string size = "SIZE(A" + std::to_string(i) + ")";
      text += "      DIMENSION A" + std::to_string(i - 1) + "(" + size +
              "+" + size + "-3)\n";
    }
    return text + "      DIMENSION A" + std::to_string(n) + "(3)\n";
  };
  mTree = parse(reverse(50) + "      PARAMETER (N = SIZE(A0))\n      END\n");
  EXPECT_EQ(dynamic_cast<const Param*>(body(*mTree).stmts.back())->int_value,
            3);
  mTree = parse(reverse(3000) +
                "      PARAMETER (N = SIZE(A0))\n      END\n");
  EXPECT_EQ(dynamic_cast<const Param*>(body(*mTree).stmts.back())->int_value,
            3);
  EXPECT_EQ(error_of(reverse(3000) + "      DATA A0 /3*1.0/\n      END\n"),
            "");
  // a cycle has no value
  EXPECT_EQ(error_of("      SUBROUTINE S(X)\n      DIMENSION A(SIZE(B))\n"
                     "      DIMENSION B(SIZE(A))\n      I = SIZE(A)\n"
                     "      END\n"), "");
  // both bounds name the next array: folding both of an unknown array took
  // time exponential in the length of the chain
  EXPECT_EQ(error_of("      SUBROUTINE S(X)\n"
                     "      DIMENSION A(SIZE(B):SIZE(B))\n"
                     "      DIMENSION B(SIZE(A):SIZE(A))\n"
                     "      I = SIZE(A)\n      END\n"), "");
  std::string both = "      SUBROUTINE S(X)\n";
  for (int i = 1; i <= 300; ++i) {
    std::string size = "SIZE(A" + std::to_string(i) + ")";
    both += "      DIMENSION A" + std::to_string(i - 1) + "(" + size + ":2*" +
            size + "-1)\n";
  }
  mTree = parse(both + "      DIMENSION A300(3)\n"
                "      PARAMETER (N = SIZE(A0))\n      END\n");
  EXPECT_EQ(dynamic_cast<const Param*>(body(*mTree).stmts.back())->int_value,
            3);
  std::string deep = "      SUBROUTINE S(X)\n";
  for (int i = 1; i <= 60; ++i)
    deep += continued("DIMENSION A" + std::to_string(i - 1) + "(" +
                      repeated("IABS(", 480) + "SIZE(A" + std::to_string(i) +
                      ")" + repeated(")", 480) + ")");
  EXPECT_EQ(error_of(deep + "      DIMENSION A60(3)\n      I = SIZE(A0)\n"
                     "      END\n"), "");
}

// Also a bound without a value is folded once: chains that start at an
// adjustable or assumed-size array, at an array dimensioned later or never,
// and circles. A later statement drops only the bounds that it changes.
TEST_F(ParserTest, ChainsOfUnknownArrayBounds) {
  // A0 to An, the bound of each made from text with # for the one before
  auto chain = [](int n, const std::string& text) {
    std::string out;
    for (int i = 1; i <= n; ++i) {
      std::string bound = text;
      for (std::size_t at; (at = bound.find('#')) != std::string::npos;)
        bound.replace(at, 1, "A" + std::to_string(i - 1));
      out += "      DIMENSION A" + std::to_string(i) + "(" + bound + ")\n";
    }
    return out;
  };
  const std::string size = "SIZE(#)";
  struct Case { std::string first; std::string bound; };
  // each in a unit of its own; many programs would take longer to time
  expect_linear_parse([&](int n) {
    std::string out;
    for (const Case& c :
         {Case{"      DIMENSION A0(N)\n", size},
          Case{"      DIMENSION A0(N)\n", "SIZE(#)+SIZE(#)-N"},
          Case{"      DIMENSION A0(N)\n", "LBOUND(#, 1):UBOUND(#, 1)"},
          Case{"      DIMENSION A0(*)\n", size}, Case{"", size}})
      out += "      SUBROUTINE S" + std::to_string(out.size()) + "(A0, N)\n" +
             c.first + chain(n, c.bound) + "      END\n";
    return out;
  }, 120);
  // the bounds are still known after the unit of an INTERFACE body
  expect_linear_parse([](int n) {
    std::string out = "      SUBROUTINE S(A0, N)\n      DIMENSION A0(N)\n";
    for (int i = 1; i <= n; ++i) {
      std::string k = std::to_string(i);
      out += "      INTERFACE\n      SUBROUTINE T" + k + "(X)\n      END\n"
             "      END INTERFACE\n      DIMENSION A" + k + "(SIZE(A" +
             std::to_string(i - 1) + "))\n";
    }
    return out + "      END\n";
  }, 120);
  // each pair makes an array of a scalar that a bound before it uses
  expect_linear_parse([&](int n) {
    std::string out;
    for (const char* use : {"(SIZEOF(X", "(SIZE(X"}) {
      std::string last = "(SIZE(A" + std::to_string(n) + "))\n";
      out += "      SUBROUTINE S" + std::to_string(out.size()) + "(A0, N)\n"
             "      DIMENSION A0(N), C0(3)\n" + chain(n, size);
      for (int i = 1; i <= n; ++i) {
        std::string k = std::to_string(i);
        out += "      DIMENSION C" + k + "(SIZE(C" + std::to_string(i - 1) +
               ")), B" + k + use + k + "))\n      DIMENSION X" + k + last;
      }
      out += "      END\n";
    }
    return out;
  }, 100);
  // in reverse, without a value at the end; every array is asked for
  expect_linear_parse([](int n) {
    std::string out;
    for (const char* end : {"A0", "X"}) {
      out += "      SUBROUTINE S" + std::to_string(out.size()) + "(Y)\n";
      std::string uses;
      for (int i = 0; i <= n; ++i) {
        std::string next = i < n ? "A" + std::to_string(i + 1) : end;
        out += "      DIMENSION A" + std::to_string(i) + "(SIZE(" + next +
               "))\n";
        uses += "      I = SIZE(A" + std::to_string(i / 2) + ")\n";
      }
      out += uses + "      END\n";
    }
    return out;
  }, 100);
}

// A bound with a KIND argument that the parser does not fold is folded once
// for each kind (kind_free_int), but not the bounds that it uses: each level
// multiplied the time by 2 in a statement function whose dummy argument hides
// an intrinsic, and by 4 or, with three KIND arguments, 64 before an error.
// The chains are short, to fail in a second or so.
TEST_F(ParserTest, KindsAreTriedForOneBoundOnly) {
  const std::string one = "IBSET(INT(0,EXPONENT(8.)),2)";
  const std::string three = one + "*IBSET(INT(0,EXPONENT(2.)),2)*"
                            "IBSET(INT(0,EXPONENT(1.)),2)";
  // A0 to An before end, the bound of each made from text with # for the size
  // of the next
  auto chain = [](int n, const std::string& text, const std::string& end) {
    std::string out = "      SUBROUTINE S(N)\n";
    for (int i = 0; i < n; ++i) {
      std::string bound = text;
      for (std::size_t at; (at = bound.find('#')) != std::string::npos;)
        bound.replace(at, 1, "SIZE(A" + std::to_string(i + 1) + ")");
      out += continued("DIMENSION A" + std::to_string(i) + "(" + bound + ")");
    }
    return out + "      DIMENSION A" + std::to_string(n) + end +
           "      END\n";
  };
  const std::string hidden = "(N)\n      F(ABS) = ABS + SIZE(A0)\n";
  const std::string bad = "(5/(SIZE(Z)-99))\n      DIMENSION Z(99)\n"
                          "      I = SIZE(A0)\n";
  const struct {
    int n;
    std::string bound;
    const std::string& end;
  } CASES[] = {{16, "#+" + one, hidden},
               {6, one + "+#", bad},
               {3, three + "+#", bad}};
  for (const auto& c : CASES) {
    auto seconds = [&](const std::string& text) {
      double best = 1e9;
      for (int i = 0; i < 5; ++i)
        best = std::min(best,
                        parser_test::cpu_seconds([&] { error_of(text); }, 1));
      return best;
    };
    std::string text = chain(c.n, c.bound, c.end);
    // ends the test: the longer chains below would not end
    ASSERT_LT(seconds(text), 0.001 + 20 * seconds(chain(c.n, "4+#", c.end)))
        << text;
    EXPECT_EQ(error_of(text).find("division by zero") != std::string::npos,
              &c.end == &bad);
  }
  // chains of any length
  for (const std::string& last : {std::string("(3)\n"), std::string("(N)\n"),
                                  hidden, std::string("(SIZE(A0))\n")})
    expect_linear_parse([&](int n) {
      return chain(n, "#+" + one + "-7+#", last);
    }, 100);
  mTree = parse(chain(3000, one + "-7+#+#",
                      "(3)\n      PARAMETER (K = SIZE(A0))\n"));
  EXPECT_EQ(dynamic_cast<const Param*>(body(*mTree).stmts.back())->int_value,
            3);
  // the same as the DIM argument, in a main program
  mTree = parse("      INTEGER A(2, 9), B(SIZE(A, " + one + "/2))\n"
                "      PARAMETER (K = SIZE(B))\n      END\n");
  EXPECT_EQ(dynamic_cast<const Param*>(body(*mTree).stmts.back())->int_value,
            9);
  // unknown only in the statement function: IABS is the intrinsic again
  mTree = parse("      SUBROUTINE S\n      DIMENSION A(IABS(-3)+" + one +
                ")\n      F(IABS) = SIZE(A)\n"
                "      PARAMETER (K = SIZE(A))\n      END\n");
  EXPECT_EQ(dynamic_cast<const Param*>(body(*mTree).stmts.back())->int_value,
            7);
}

// check_constants keeps its table of folded values from one statement to the
// next; clearing one that a huge expression grew took time in all of them.
TEST_F(ParserTest, HugeExpressionDoesNotSlowLaterOnes) {
  auto text = [](int n) {
    std::string out =
        continued("X = ABS(1.0" + repeated("+1.0", 20 * n) + ")");
    for (int i = 0; i < n; ++i) out += "      Y = ABS(2.0*3.0)\n";
    return out + "      END\n";
  };
  expect_linear_parse(text, 1000);
}

TEST_F(ParserTest, ManySections) {
  expect_linear_parse([](int n) {
    return "      REAL A(9)\n" +
           continued("A(1:3) = A(2:4)" + repeated("+A(3:1:-1)", 10 * n)) +
           "      END\n";
  }, 1000);
  EXPECT_EQ(error_of("      REAL A(9)\n" +
                     continued("X = SIN(A(" + repeated("(", 100000) + "1" +
                               repeated(")", 100000) + ":2))") + "      END\n"),
            "line 10: expression nested too deeply (limit 512)");
}

// A logical IF chained 50000 times was split by a recursion per IF in the
// lexer; CHARACTER PARAMETERs naming each other were folded by one per
// link at their first use, now when each is defined.
TEST_F(ParserTest, LongChainsOfStatementsParts) {
  EXPECT_EQ(error_of("      LOGICAL L\n" +
                     continued(repeated("IF(L)", 50000) + "X=1") +
                     "      END\n"),
            "line 2: logical IF statement not allowed in a logical IF");
  const int n = 50000;
  std::string text = "      CHARACTER*4 P0\n      PARAMETER (P0 = '(I5)')\n";
  for (int i = 1; i < n; ++i)
    text += "      CHARACTER*4 P" + std::to_string(i) + "\n"
            "      PARAMETER (P" + std::to_string(i) + " = P" +
            std::to_string(i - 1) + ")\n";
  text += "      WRITE (6, P" + std::to_string(n - 1) + ") 1\n      END\n";
  mTree = parse(text);
  const auto* write = dynamic_cast<const Write*>(body(*mTree).stmts.back());
  ASSERT_NE(write, nullptr);
  ASSERT_NE(write->format, nullptr);
  EXPECT_EQ(write->format->text, "(I5)");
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
