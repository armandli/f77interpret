#include <initializer_list>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ast.h>
#include <ast_debug_printer.h>
#include <parser.h>
#include <symbol_table.h>

#include <parser_fixture.h>

// Statement order, BLOCK DATA contents, unit and ENTRY names, INTERFACE
// blocks and references between the units of a file (parser slice E,
// ADR-035, ADR-036). Expected acceptance and rejection come from gfortran
// -std=legacy -fsyntax-only.

namespace f77i {

using parser_test::source;

namespace {

struct ErrorCase {
  std::initializer_list<std::string> lines;
  std::string error;
};

template <typename T>
const T* as(const ASTNode* node) {
  const T* out = dynamic_cast<const T*>(node);
  if (out == nullptr) throw std::runtime_error("unexpected node type");
  return out;
}

} // namespace

struct ParserOrderTest : ParserTest {
protected:
  // Each case is a unit without its END; "" expects it to parse.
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
// Statement order
// ============================================================

TEST_F(ParserOrderTest, SpecificationAfterExecutableThrows) {
  expect_errors({
    {{"X = 1", "INTEGER I"},
     "line 2: type statement cannot follow executable statements"},
    {{"X = 1", "DIMENSION A(3)"},
     "line 2: DIMENSION statement cannot follow executable statements"},
    {{"X = 1", "COMMON /B/ Y"},
     "line 2: COMMON statement cannot follow executable statements"},
    {{"X = 1", "PARAMETER (N = 1)"},
     "line 2: PARAMETER statement cannot follow executable statements"},
    {{"X = 1", "EXTERNAL F"},
     "line 2: EXTERNAL statement cannot follow executable statements"},
    {{"X = 1", "INTRINSIC SIN"},
     "line 2: INTRINSIC statement cannot follow executable statements"},
    {{"X = 1", "SAVE Y"},
     "line 2: SAVE statement cannot follow executable statements"},
    {{"X = 1", "EQUIVALENCE (X, Y)"},
     "line 2: EQUIVALENCE statement cannot follow executable statements"},
    {{"x = 1", "double precision d"},
     "line 2: type statement cannot follow executable statements"},
    {{"SUBROUTINE S", "Y = 1", "ENTRY E", "INTEGER I"},
     "line 4: type statement cannot follow executable statements"},
    {{"X = 1", "IMPLICIT INTEGER (A)"},
     "line 2: IMPLICIT must precede all other specification statements "
     "except PARAMETER"},
    {{"PROGRAM P", "X = 1", "INTERFACE", "SUBROUTINE S(A)", "END SUBROUTINE",
      "END INTERFACE"},
     "line 3: INTERFACE statement cannot follow executable statements"},
    // a header inside a unit keeps its own message; a typed one there
    // declares an array FUNCTIONF, as in gfortran (ADR-043)
    {{"X = 1", "FUNCTION F(X)"},
     "line 2: FUNCTION statement inside a program unit (missing END?)"},
    {{"X = 1", "REAL FUNCTION F(X)"},
     "line 2: type statement cannot follow executable statements"},
  });
}

TEST_F(ParserOrderTest, AllowedOrders) {
  expect_errors({
    // DATA may follow executable statements and precede specifications
    {{"X = 1", "DATA Y /1.0/", "Y = X"}, ""},
    {{"DATA Y /1.0/", "INTEGER I"}, ""},
    {{"DATA Y /1.0/", "PARAMETER (N = 1)"}, ""},
    {{"X = 1", "   10 FORMAT (I5)", "DATA Y /1.0/"}, ""},
    // gfortran accepts specifications after statement functions
    {{"F(X) = X", "INTEGER I"}, ""},
    {{"F(X) = X", "DATA Y /1.0/"}, ""},
    {{"F(X) = X", "PARAMETER (N = 1)"}, ""},
    // FORMAT and ENTRY anywhere after the header
    {{"   10 FORMAT (I5)", "IMPLICIT INTEGER (A)"}, ""},
    {{"   10 FORMAT (I5)", "INTEGER I", "F(X) = X", "   20 FORMAT (I5)",
      "Y = 1", "   30 FORMAT (I5)"}, ""},
    {{"SUBROUTINE S", "INTEGER I", "ENTRY E", "REAL Y", "F(X) = X"}, ""},
    {{"SUBROUTINE S", "ENTRY E", "F(X) = X", "Y = 1"}, ""},
    {{"PARAMETER (N = 1)", "IMPLICIT INTEGER (A)"}, ""},
  });
}

TEST_F(ParserOrderTest, TypeStatementAfterUse) {
  expect_errors({
    // gfortran: "Symbol 'x' at (1) already has basic type of REAL"
    {{"DATA X /1.0/", "INTEGER X"},
     "line 2: 'X' already has the implicit type REAL from an earlier use; "
     "declare it INTEGER before that"},
    {{"DATA I /1/", "REAL I"},
     "line 2: 'I' already has the implicit type INTEGER from an earlier "
     "use; declare it REAL before that"},
    {{"F(X) = X", "INTEGER X"},
     "line 2: 'X' already has the implicit type REAL from an earlier use; "
     "declare it INTEGER before that"},
    {{"F(X) = X + Y", "INTEGER Y"},
     "line 2: 'Y' already has the implicit type REAL from an earlier use; "
     "declare it INTEGER before that"},
    {{"SUBROUTINE S(A, N)", "DIMENSION A(N)", "INTEGER*2 N"},
     "line 3: 'N' already has the implicit type INTEGER from an earlier "
     "use; declare it INTEGER*2 before that"},
    {{"DIMENSION A(3)", "DATA (A(I), I=1,3) /3*1.0/", "REAL I"},
     "line 3: 'I' already has the implicit type INTEGER from an earlier "
     "use; declare it REAL before that"},
    // stricter than gfortran, which accepts these and keeps the type
    // (ADR-035): the nodes would hold a stale type
    {{"F(X) = X", "INTEGER F"},
     "line 2: 'F' already has the implicit type REAL from an earlier use; "
     "declare it INTEGER before that"},
    {{"F(X) = G(X)", "INTEGER G"},
     "line 2: 'G' already has the implicit type REAL from an earlier use; "
     "declare it INTEGER before that"},
    // the same type, a later use and IMPLICIT NONE are fine
    {{"DATA X /1.0/", "REAL X"}, ""},
    {{"F(X) = X", "REAL F, X"}, ""},
    {{"SUBROUTINE S(A, N)", "DIMENSION A(N)", "INTEGER N"}, ""},
    {{"PARAMETER (L = 3)", "CHARACTER*(L) C", "INTEGER L"}, ""},
    {{"SUBROUTINE S(A, N)", "IMPLICIT NONE", "REAL A", "DIMENSION A(N)",
      "INTEGER N"}, ""},
    {{"COMMON /B/ X", "INTEGER X"}, ""},
    {{"SAVE X", "INTEGER X"}, ""},
    // gfortran: "DATA array 'x' at (1) must be specified in a previous
    // declaration"
    {{"DATA X /1.0/", "DIMENSION X(1)"},
     "line 2: 'X' is used before as a scalar or function; dimension it "
     "before its first use"},
    {{"SUBROUTINE S(A, N)", "DIMENSION A(N)", "DIMENSION N(2)"},
     "line 3: 'N' is used before as a scalar or function; dimension it "
     "before its first use"},
  });
}

TEST_F(ParserOrderTest, EquivalencedNamesTakeLaterTypes) {
  mTree = parse(source({
    "EQUIVALENCE (X, Y), (A(2), B)", "INTEGER X", "DIMENSION A(3)",
    "DOUBLE PRECISION A", "END",
  }));
  const auto* group = as<Equivalence>(body(*mTree).stmts.at(0));
  EXPECT_EQ(as<Var>(group->items.at(0))->rtype.type, TY::INTEGER);
  EXPECT_EQ(as<Var>(group->items.at(1))->rtype.type, TY::REAL);
  group = as<Equivalence>(body(*mTree).stmts.at(1));
  const auto* element = as<Indexing>(group->items.at(0));
  EXPECT_EQ(element->rtype.type, TY::DOUBLE);
  EXPECT_EQ(element->variable->rtype.type, TY::DOUBLE);
}

// ============================================================
// BLOCK DATA
// ============================================================

TEST_F(ParserOrderTest, BlockDataHoldsSpecificationsOnly) {
  expect_errors({
    {{"BLOCK DATA", "COMMON /B/ X", "X = 1"},
     "line 3: assignment statement is not allowed in BLOCK DATA"},
    {{"BLOCK DATA", "   10 CONTINUE"},
     "line 2: CONTINUE statement is not allowed in BLOCK DATA"},
    {{"BLOCK DATA", "GO TO 10"},
     "line 2: GOTO statement is not allowed in BLOCK DATA"},
    {{"BLOCK DATA", "STOP"}, "line 2: STOP statement is not allowed in "
     "BLOCK DATA"},
    {{"BLOCK DATA", "RETURN"}, "line 2: RETURN statement is not allowed in "
     "BLOCK DATA"},
    {{"BLOCK DATA", "IF (.TRUE.) THEN", "END IF"},
     "line 2: IF statement is not allowed in BLOCK DATA"},
    {{"BLOCK DATA", "PRINT *, 1"},
     "line 2: PRINT statement is not allowed in BLOCK DATA"},
    {{"BLOCK DATA", "CALL S"},
     "line 2: CALL statement is not allowed in BLOCK DATA"},
    {{"BLOCK DATA", "DO I = 1, 2", "END DO"},
     "line 2: DO statement is not allowed in BLOCK DATA"},
    {{"BLOCK DATA", "DO 10 I = 1, 2"},
     "line 2: DO statement is not allowed in BLOCK DATA"},
    {{"BLOCK DATA", "EXTERNAL F"},
     "line 2: EXTERNAL statement is not allowed in BLOCK DATA"},
    {{"BLOCK DATA", "F(X) = X"},
     "line 2: statement function statement is not allowed in BLOCK DATA"},
    {{"BLOCK DATA", "INTERFACE", "SUBROUTINE S", "END SUBROUTINE",
      "END INTERFACE"},
     "line 2: INTERFACE statement is not allowed in BLOCK DATA"},
    // gfortran: "BLOCK DATA element 'x' at (1) must be in COMMON"
    {{"BLOCK DATA", "DATA X /1.0/"},
     "line 2: BLOCK DATA initializes 'X', which is not in COMMON"},
    {{"BLOCK DATA", "INTEGER N /1/"},
     "line 2: BLOCK DATA initializes 'N', which is not in COMMON"},
    // gfortran accepts it only with the groups in the other order
    {{"BLOCK DATA", "COMMON /C/ X", "EQUIVALENCE (Y, Z), (Z, X)",
      "DATA Y /1.0/"}, ""},
    {{"BLOCK DATA", "COMMON /C/ X", "EQUIVALENCE (Y, Z), (W, X)",
      "DATA Y /1.0/"},
     "line 4: BLOCK DATA initializes 'Y', which is not in COMMON"},
    {{"BLOCK DATA", "COMMON /C/ X", "EQUIVALENCE (X, Y)", "DATA Y /1.0/"},
     ""},
    {{"BLOCK DATA", "DATA X /1.0/", "COMMON /C/ X"}, ""},
    {{"BLOCK DATA B", "IMPLICIT INTEGER (A)", "PARAMETER (N = 2)",
      "INTEGER X(N)", "DIMENSION Y(N)", "COMMON /C/ X, Y", "SAVE /C/",
      "EQUIVALENCE (X(1), Z)", "INTRINSIC SIN", "DATA X /1, 2/"}, ""},
  });
}

// ============================================================
// Unit names and ENTRY
// ============================================================

TEST_F(ParserOrderTest, UnitNamesAreNotData) {
  expect_errors({
    // gfortran: "Symbol 'sub1' at (1) cannot have a type"
    {{"SUBROUTINE S", "INTEGER S"},
     "line 2: 'S' is the name of the SUBROUTINE and cannot have a type"},
    {{"SUBROUTINE S", "S = 1"},
     "line 2: 'S' is the name of the SUBROUTINE and cannot be assigned"},
    {{"SUBROUTINE S", "X = S"},
     "line 2: 'S' is the name of the SUBROUTINE and cannot be used in an "
     "expression"},
    {{"SUBROUTINE S", "CALL S"},
     "line 2: 'S' cannot be called recursively from its own unit "
     "(RECURSIVE is not supported)"},
    {{"SUBROUTINE S", "EXTERNAL S"},
     "line 2: 'S' is the name of the SUBROUTINE and cannot be EXTERNAL"},
    {{"SUBROUTINE S", "DIMENSION S(3)"},
     "line 2: 'S' is the name of the SUBROUTINE and cannot be an array"},
    {{"SUBROUTINE S", "COMMON /C/ S"},
     "line 2: 'S' is the name of the SUBROUTINE and cannot appear in COMMON"},
    {{"PROGRAM P", "P = 1"},
     "line 2: 'P' is the name of the main program and cannot be assigned"},
    {{"PROGRAM P", "INTEGER P"},
     "line 2: 'P' is the name of the main program and cannot have a type"},
    {{"PROGRAM P", "CALL P"},
     "line 2: 'P' is the name of the main program and cannot be called"},
    {{"BLOCK DATA B", "INTEGER B"},
     "line 2: 'B' is the name of the BLOCK DATA unit and cannot have a type"},
    {{"BLOCK DATA B", "COMMON /C/ B"},
     "line 2: 'B' is the name of the BLOCK DATA unit and cannot appear in "
     "COMMON"},
    {{"SUBROUTINE S", "DO 10 S = 1, 2", "   10 CONTINUE"},
     "line 2: 'S' is the name of the SUBROUTINE and cannot be a DO "
     "variable"},
    // a SUBROUTINE may pass itself (gfortran warns about recursion)
    {{"SUBROUTINE S", "EXTERNAL T", "CALL T(S)"}, ""},
    // a FUNCTION's name is its result variable
    {{"FUNCTION F(A)", "F = A", "X = F"}, ""},
    {{"FUNCTION F(A)", "F = F(A)"},
     "line 2: 'F' cannot be called recursively from its own unit (RECURSIVE "
     "is not supported)"},
    // other units' names are global names
    {{"SUBROUTINE S", "END", "SUBROUTINE T", "X = S"}, ""},
  });
}

TEST_F(ParserOrderTest, EntryNameConflicts) {
  expect_errors({
    // gfortran: "VARIABLE attribute of 'x' conflicts with PROCEDURE
    // attribute"
    {{"SUBROUTINE S", "X = 1", "ENTRY X"},
     "line 3: ENTRY name 'X' is already used as a variable"},
    {{"FUNCTION F(A)", "X = 1", "ENTRY X(A)", "F = 1"},
     "line 3: ENTRY name 'X' is already used as a variable"},
    {{"FUNCTION F(A)", "G = 1.0", "ENTRY G(A)", "F = 1"},
     "line 3: ENTRY name 'G' is already used as a variable"},
    // gfortran: "cannot be called recursively, as subroutine 's' is not
    // RECURSIVE"
    {{"SUBROUTINE S", "CALL E", "ENTRY E"},
     "line 3: ENTRY name 'E' is already called in its own unit (RECURSIVE "
     "is not supported)"},
    {{"SUBROUTINE S", "ENTRY E", "CALL E"},
     "line 3: 'E' cannot be called recursively from its own unit (RECURSIVE "
     "is not supported)"},
    {{"FUNCTION F(A)", "F = G(A)", "ENTRY G(A)"},
     "line 3: ENTRY name 'G' is already called in its own unit (RECURSIVE "
     "is not supported)"},
    {{"FUNCTION F(A)", "ENTRY G(A)", "F = G(A)"},
     "line 3: 'G' cannot be called recursively from its own unit (RECURSIVE "
     "is not supported)"},
    {{"FUNCTION F(A)", "ENTRY G(A)", "CALL G(A)", "F = 1"},
     "line 3: 'G' cannot be called recursively from its own unit (RECURSIVE "
     "is not supported)"},
    {{"SUBROUTINE S", "ENTRY E", "REAL E"},
     "line 3: ENTRY name 'E' of a SUBROUTINE cannot have a type"},
    // gfortran accepts these
    {{"SUBROUTINE S", "REAL E", "ENTRY E"}, ""},
    {{"SUBROUTINE S", "EXTERNAL T", "CALL T(E)", "ENTRY E"}, ""},
    {{"SUBROUTINE S", "CALL T", "ENTRY E"}, ""},
    {{"FUNCTION F(A)", "ENTRY G(A)", "G = 1.0", "X = G"}, ""},
    {{"SUBROUTINE S", "ENTRY E", "END", "SUBROUTINE T", "CALL E"}, ""},
  });
}

// ============================================================
// INTERFACE blocks
// ============================================================

TEST_F(ParserOrderTest, InterfaceBlocks) {
  mTree = parse(source({
    "PROGRAM P", "INTERFACE", "FUNCTION F(X)", "INTEGER X", "INTEGER F",
    "END FUNCTION", "SUBROUTINE S(A)", "REAL A", "END SUBROUTINE S",
    "INTEGER*2 FUNCTION H(X)", "END", "END INTERFACE", "I = F(1)",
    "J = H(1.0)", "CALL S(1.0)", "END",
  }));
  const auto* prog = as<Prog>(mTree->units.at(0));
  const auto* node = as<Interface>(prog->body.stmts.at(0));
  EXPECT_TRUE(node->name.empty());
  ASSERT_EQ(node->bodies.size(), 3u);
  const auto* f = as<Function>(node->bodies[0]);
  EXPECT_EQ(f->return_type.type, TY::INTEGER);
  EXPECT_TRUE(f->symbols.find("X")->get().dummy);
  EXPECT_EQ(as<Sub>(node->bodies[1])->name, "S");
  EXPECT_EQ(as<Function>(node->bodies[2])->return_type.size, 2u);
  // the names are procedures of the enclosing unit with their types
  EXPECT_TRUE(prog->symbols.find("F")->get().external);
  EXPECT_EQ(prog->symbols.type_of("H").size, 2u);
  const auto* call = as<Call>(as<Assign>(prog->body.stmts.at(2))->expr);
  EXPECT_EQ(call->rtype.size, 2u);
  std::string text = printed();
  EXPECT_NE(text.find("Interface\n        Function { name=\"F\""),
            std::string::npos) << text;
}

TEST_F(ParserOrderTest, GenericInterfaceTakesItsFunctionsType) {
  mTree = parse(source({
    "PROGRAM P", "INTERFACE G", "FUNCTION F(X)", "INTEGER X, F",
    "END FUNCTION F", "END INTERFACE G", "I = G(1)", "END",
    // resource/interface_1.f's form, inside a unit
    "subroutine t", "interface doc", "function doc( x )", "Integer x",
    "Integer doc", "end function", "end interface", "i = doc(1)", "end",
  }));
  const auto* prog = as<Prog>(mTree->units.at(0));
  EXPECT_EQ(as<Interface>(prog->body.stmts.at(0))->name, "G");
  EXPECT_EQ(prog->symbols.type_of("G").type, TY::INTEGER);
  EXPECT_TRUE(prog->symbols.find("G")->get().external);
  const auto* sub = as<Sub>(mTree->units.at(1));
  EXPECT_EQ(sub->symbols.type_of("doc").type, TY::INTEGER);
}

TEST_F(ParserOrderTest, InterfaceErrors) {
  expect_errors({
    {{"PROGRAM P", "INTERFACE G", "FUNCTION F(X)", "END FUNCTION F",
      "END INTERFACE H"},
     "line 5: END INTERFACE 'H' does not match INTERFACE 'G'"},
    {{"PROGRAM P", "INTERFACE", "FUNCTION F(X)", "END FUNCTION G",
      "END INTERFACE"},
     "line 4: END FUNCTION 'G' does not match 'F'"},
    {{"PROGRAM P", "INTERFACE", "SUBROUTINE S(A)", "A = 1",
      "END SUBROUTINE", "END INTERFACE"},
     "line 4: assignment statement is not allowed in an INTERFACE body"},
    {{"PROGRAM P", "INTERFACE", "SUBROUTINE S(A)", "DATA X /1.0/",
      "END SUBROUTINE", "END INTERFACE"},
     "line 4: DATA statement is not allowed in an INTERFACE body"},
    {{"PROGRAM P", "INTERFACE", "SUBROUTINE S(A)", "ENTRY T",
      "END SUBROUTINE", "END INTERFACE"},
     "line 4: ENTRY statement is not allowed in an INTERFACE body"},
    {{"PROGRAM P", "INTERFACE", "SUBROUTINE S(A)", "   10 FORMAT (I5)",
      "END SUBROUTINE", "END INTERFACE"},
     "line 4: FORMAT statement is not allowed in an INTERFACE body"},
    {{"PROGRAM P", "INTERFACE", "X = 1", "END INTERFACE"},
     "line 3: expected a FUNCTION or SUBROUTINE interface body or END "
     "INTERFACE"},
    {{"PROGRAM P", "INTERFACE", "SUBROUTINE S(A)", "END SUBROUTINE"},
     "line 5: expected a FUNCTION or SUBROUTINE interface body or END "
     "INTERFACE"},
    {{"PROGRAM P", "INTERFACE", "SUBROUTINE S", "END SUBROUTINE",
      "   10 END INTERFACE"},
     "line 5: END INTERFACE cannot have a statement label"},
  });
}

TEST_F(ParserOrderTest, InterfaceNameConflicts) {
  expect_errors({
    // gfortran: "Symbol 'f' at (1) already has basic type of INTEGER"
    {{"PROGRAM P", "INTEGER F", "INTERFACE", "FUNCTION F(X)", "INTEGER F",
      "END FUNCTION", "END INTERFACE"},
     "line 3: 'F' is already declared or used and cannot have an interface"},
    {{"PROGRAM P", "EXTERNAL F", "INTERFACE", "FUNCTION F(X)",
      "END FUNCTION", "END INTERFACE"},
     "line 3: 'F' is already declared or used and cannot have an interface"},
    {{"PROGRAM P", "PARAMETER (K = 1)", "INTERFACE", "FUNCTION K(X)",
      "END FUNCTION", "END INTERFACE"},
     "line 3: 'K' is already declared or used and cannot have an interface"},
    {{"PROGRAM P", "INTERFACE", "END INTERFACE"}, ""},
    // a dummy procedure may have an interface
    {{"SUBROUTINE S(F)", "INTERFACE", "FUNCTION F(X)", "REAL F, X",
      "END FUNCTION", "END INTERFACE", "Y = F(1.0)"}, ""},
  });
}

// ============================================================
// References between the units of a file
// ============================================================

// gfortran -std=legacy: one global namespace for units, ENTRY names,
// COMMON blocks and the procedures the file references ("Global name 's'
// at (1) is already being used as a SUBROUTINE at (2)", "COMMON block 's'
// at (1) uses the same global identifier as entity at (2)", "Global name
// 'q' at (1) is already being used as a COMMON at (2)").
TEST_F(ParserOrderTest, GlobalNames) {
  expect_errors({
    {{"SUBROUTINE S", "END", "SUBROUTINE S"},
     "line 3: global name 'S' is already being used as a SUBROUTINE at "
     "line 1"},
    {{"SUBROUTINE S", "END", "FUNCTION S(X)", "S = X"},
     "line 3: global name 'S' is already being used as a SUBROUTINE at "
     "line 1"},
    {{"FUNCTION F(X)", "F = X", "END", "FUNCTION F(X)", "F = X"},
     "line 4: global name 'F' is already being used as a FUNCTION at line 1"},
    {{"PROGRAM P", "END", "SUBROUTINE P"},
     "line 3: global name 'P' is already being used as a PROGRAM at line 1"},
    {{"PROGRAM P", "END", "BLOCK DATA P"},
     "line 3: global name 'P' is already being used as a PROGRAM at line 1"},
    {{"BLOCK DATA B", "END", "BLOCK DATA B"},
     "line 3: global name 'B' is already being used as a BLOCK DATA at "
     "line 1"},
    {{"BLOCK DATA", "END", "BLOCK DATA"},
     "line 3: blank BLOCK DATA conflicts with the blank BLOCK DATA at line "
     "1"},
    {{"SUBROUTINE S", "ENTRY E", "END", "SUBROUTINE E"},
     "line 4: global name 'E' is already being used as a SUBROUTINE at "
     "line 2"},
    {{"SUBROUTINE S", "ENTRY E", "END", "SUBROUTINE T", "ENTRY E"},
     "line 5: global name 'E' is already being used as a SUBROUTINE at "
     "line 2"},
    // COMMON blocks: a unit conflict at the COMMON, a reference conflict
    // at the later of the two
    {{"SUBROUTINE S", "COMMON /S/ X"},
     "line 2: COMMON block /S/ uses the same global name as the SUBROUTINE "
     "'S' at line 1"},
    {{"PROGRAM P", "COMMON /P/ X"},
     "line 2: COMMON block /P/ uses the same global name as the PROGRAM 'P' "
     "at line 1"},
    {{"BLOCK DATA B", "COMMON /B/ X", "DATA X /1.0/"},
     "line 2: COMMON block /B/ uses the same global name as the BLOCK DATA "
     "'B' at line 1"},
    // a unit or ENTRY after the COMMON: still reported at the COMMON
    {{"SUBROUTINE S", "COMMON /F/ X", "END", "FUNCTION F(Y)", "F = Y"},
     "line 2: COMMON block /F/ uses the same global name as the FUNCTION "
     "'F' at line 4"},
    {{"SUBROUTINE S", "COMMON /E/ X", "RETURN", "ENTRY E"},
     "line 2: COMMON block /E/ uses the same global name as the SUBROUTINE "
     "'E' at line 4"},
    {{"SUBROUTINE S", "ENTRY Q", "COMMON /Q/ X"},
     "line 3: COMMON block /Q/ uses the same global name as the SUBROUTINE "
     "'Q' at line 2"},
    {{"PROGRAM P", "COMMON /Q/ X", "CALL Q"},
     "line 3: global name 'Q' is already being used as a COMMON block at "
     "line 2"},
    {{"PROGRAM P", "COMMON /Q/ X", "Y = Q(1)"},
     "line 3: global name 'Q' is already being used as a COMMON block at "
     "line 2"},
    {{"PROGRAM P", "CALL Q", "END", "SUBROUTINE S", "COMMON /Q/ X"},
     "line 5: COMMON block /Q/ uses the same global name as the subroutine "
     "'Q' referenced at line 2"},
    {{"PROGRAM P", "COMMON /Q/ X", "END", "SUBROUTINE S", "CALL Q"},
     "line 5: global name 'Q' is already being used as a COMMON block at "
     "line 2"},
    // of several conflicts the first in the file
    {{"SUBROUTINE S", "COMMON /T/ X", "END", "SUBROUTINE U", "COMMON /S/ Y",
      "END", "SUBROUTINE T"},
     "line 2: COMMON block /T/ uses the same global name as the SUBROUTINE "
     "'T' at line 7"},
    // gfortran: "COMMON block 'q' at (1) cannot have the EXTERNAL
    // attribute"
    {{"PROGRAM P", "COMMON /Q/ X", "EXTERNAL Q"},
     "line 3: COMMON block /Q/ cannot have the EXTERNAL attribute"},
    {{"SUBROUTINE S(Q)", "EXTERNAL Q", "COMMON /Q/ X"},
     "line 3: COMMON block /Q/ cannot have the EXTERNAL attribute"},
    // no conflict: a name of the main program without PROGRAM statement,
    // variables, intrinsics, statement functions, dummy procedures,
    // EXTERNAL names only passed on, interface bodies, COMMON in two units
    {{"COMMON /MAIN/ X"}, ""},
    {{"PROGRAM P", "COMMON /Q/ X", "Y = Q", "Z = SIN(1.0)", "END",
      "SUBROUTINE T", "COMMON /SIN/ A, Q", "R(B) = B + 1", "C = R(1.0)",
      "END", "SUBROUTINE S(R)", "COMMON /R/ D", "CALL R", "END",
      "SUBROUTINE U", "EXTERNAL Q", "CALL V(Q)"}, ""},
    {{"PROGRAM P", "INTERFACE", "SUBROUTINE Q(A)", "END SUBROUTINE",
      "END INTERFACE", "END", "SUBROUTINE S", "COMMON /Q/ Y"}, ""},
    // gfortran extension intrinsics are no global names unless EXTERNAL
    {{"PROGRAM P", "COMMON /IARGC/ A", "N = IARGC()"}, ""},
    {{"PROGRAM P", "COMMON /EXIT/ A", "CALL EXIT(0)"}, ""},
    {{"PROGRAM P", "CALL EXIT(0)", "END", "SUBROUTINE S", "COMMON /EXIT/ A"},
     ""},
    {{"PROGRAM P", "EXTERNAL EXIT", "CALL EXIT(0)", "END", "SUBROUTINE S",
      "COMMON /EXIT/ A"},
     "line 6: COMMON block /EXIT/ uses the same global name as the "
     "subroutine 'EXIT' referenced at line 3"},
    // gfortran: "COMMON block 'sin' at (1) is also an intrinsic procedure"
    {{"PROGRAM P", "INTRINSIC SIN", "COMMON /SIN/ A"},
     "line 3: COMMON block /SIN/ is also an intrinsic procedure"},
    {{"PROGRAM P", "COMMON /SIN/ A", "INTRINSIC SIN"},
     "line 3: COMMON block /SIN/ is also an intrinsic procedure"},
    // an interface body's name is EXTERNAL in its unit
    {{"PROGRAM P", "INTERFACE", "SUBROUTINE Q(A)", "END SUBROUTINE",
      "END INTERFACE", "COMMON /Q/ X"},
     "line 6: COMMON block /Q/ cannot have the EXTERNAL attribute"},
  });
}

// END PROGRAM, END SUBROUTINE, END FUNCTION and END BLOCK DATA [name]
// (Fortran 90; gfortran -std=legacy accepts them in every unit: "Expecting
// END SUBROUTINE statement", "Expected label 's' for END SUBROUTINE
// statement", "Syntax error in END PROGRAM statement").
TEST_F(ParserOrderTest, EndStatementForms) {
  mTree = parse(source({
    "PROGRAM P", "X = 1", "END PROGRAM P", "SUBROUTINE S", "END SUBROUTINE",
    "FUNCTION F(X)", "F = X", "ENDFUNCTIONF", "BLOCK DATA B",
    "END BLOCK DATA B", "BLOCK DATA", "END BLOCKDATA",
    "SUBROUTINE T", "   10 END SUBROUTINE", "INTEGER FUNCTION G(X)",
    "G = 1", "END FUNCTION G",
  }));
  ASSERT_EQ(mTree->units.size(), 7u);
  EXPECT_EQ(as<Sub>(mTree->units.at(5))->name, "T");
  EXPECT_EQ(as<Function>(mTree->units.at(6))->return_type.type,
            TY::INTEGER);
  EXPECT_EQ(error_of(source({"X = 1", "END PROGRAM"})), "");
  struct Case {
    std::vector<std::string> lines;
    const char* error;
  };
  const Case cases[] = {
    {{"PROGRAM P", "END PROGRAM Q"}, "line 2: END PROGRAM 'Q' does not match "
                                     "'P'"},
    {{"SUBROUTINE S", "END SUBROUTINE T"},
     "line 2: END SUBROUTINE 'T' does not match 'S'"},
    {{"SUBROUTINE S", "ENTRY E", "END SUBROUTINE E"},
     "line 3: END SUBROUTINE 'E' does not match 'S'"},
    {{"SUBROUTINE S", "END FUNCTION S"},
     "line 2: END FUNCTION cannot end a SUBROUTINE (expecting END "
     "SUBROUTINE)"},
    {{"SUBROUTINE S", "END BLOCKDATA"},
     "line 2: END BLOCK DATA cannot end a SUBROUTINE (expecting END "
     "SUBROUTINE)"},
    {{"FUNCTION F(X)", "F = X", "END PROGRAM"},
     "line 3: END PROGRAM cannot end a FUNCTION (expecting END FUNCTION)"},
    {{"X = 1", "END PROGRAM P"},
     "line 2: END PROGRAM 'P' ends a unit without a name"},
    {{"BLOCK DATA", "END BLOCK DATA B"},
     "line 2: END BLOCK DATA 'B' ends a unit without a name"},
    {{"SUBROUTINE S(L)", "LOGICAL L", "IF (L) THEN", "END SUBROUTINE S"},
     "line 4: the IF block at line 3 is not closed before END (missing END "
     "IF)"},
    {{"PROGRAM P", "INTERFACE", "FUNCTION F(X)", "END SUBROUTINE",
      "END INTERFACE", "END"},
     "line 4: END SUBROUTINE cannot end a FUNCTION (expecting END "
     "FUNCTION)"},
  };
  for (const Case& c : cases) {
    std::string text;
    for (const std::string& line : c.lines) text += source({line});
    EXPECT_EQ(error_of(text), c.error) << text;
  }
}

TEST_F(ParserOrderTest, ProcedureReferencesMatchTheirUnits) {
  expect_errors({
    // gfortran: "Return type mismatch of function 'f' at (1)
    // (REAL(4)/INTEGER(4))"
    {{"INTEGER FUNCTION F()", "F = 1", "END", "SUBROUTINE S", "X = F()"},
     "line 5: return type mismatch of function 'F': referenced as REAL, "
     "defined as INTEGER"},
    {{"SUBROUTINE S", "X = F()", "END", "INTEGER FUNCTION F()", "F = 1"},
     "line 2: return type mismatch of function 'F': referenced as REAL, "
     "defined as INTEGER"},
    {{"INTEGER*2 FUNCTION F()", "F = 1", "END", "SUBROUTINE S", "I = F()"},
     "line 5: return type mismatch of function 'F': referenced as REAL, "
     "defined as INTEGER*2"},
    {{"CHARACTER*8 FUNCTION F()", "F = 'A'", "END", "SUBROUTINE S",
      "CHARACTER*4 F, C", "C = F()"},
     "line 6: return type mismatch of function 'F': referenced as "
     "CHARACTER*4, defined as CHARACTER*8"},
    {{"FUNCTION F()", "INTEGER G", "F = 1", "ENTRY G()", "G = 1", "END",
      "SUBROUTINE S", "X = G()"},
     "line 8: return type mismatch of function 'G': referenced as REAL, "
     "defined as INTEGER"},
    {{"SUBROUTINE T", "END", "SUBROUTINE S", "X = T()"},
     "line 4: 'T' is a SUBROUTINE of this file, not a function"},
    {{"FUNCTION F()", "F = 1", "END", "SUBROUTINE S", "CALL F"},
     "line 5: 'F' is a FUNCTION of this file, not a subroutine"},
    // gfortran: "Global name 'b' at (1) is already being used as a BLOCK
    // DATA"
    {{"BLOCK DATA B", "END", "SUBROUTINE S", "CALL B"},
     "line 4: 'B' is a BLOCK DATA unit of this file, not a subroutine"},
    {{"BLOCK DATA B", "END", "SUBROUTINE S", "X = B()"},
     "line 4: 'B' is a BLOCK DATA unit of this file, not a function"},
    {{"PROGRAM P", "END", "SUBROUTINE S", "CALL P"},
     "line 4: 'P' is a main program of this file, not a subroutine"},
    // gfortran: "'f' at (1) has a type, which is not consistent with the
    // CALL"
    {{"EXTERNAL F", "INTEGER F", "CALL F"},
     "line 3: 'F' has a type, so it is a function, not a subroutine"},
    {{"PROGRAM P", "INTERFACE", "FUNCTION F(X)", "END FUNCTION",
      "END INTERFACE", "CALL F(1.0)"},
     "line 6: 'F' has a type, so it is a function, not a subroutine"},
    {{"INTEGER FUNCTION F()", "F = 1", "END", "SUBROUTINE S", "INTEGER F",
      "I = F()"}, ""},
    // a dummy procedure is not the global one
    {{"INTEGER FUNCTION F()", "F = 1", "END", "SUBROUTINE S(F)", "X = F()"},
     ""},
  });
}

// A name is a function, a subroutine or a variable in a unit. gfortran:
// "'f' at (1) has a type, which is not consistent with the CALL at (2)",
// "Unexpected use of subroutine name 'f' at (1)", "VARIABLE attribute of
// 'g' conflicts with PROCEDURE attribute at (1)".
TEST_F(ParserOrderTest, CallAndFunctionReference) {
  expect_errors({
    {{"X = F(1.0)", "CALL F(Y)"},
     "line 2: 'F' is a function, not a subroutine"},
    {{"CALL F(Y)", "X = F(1.0)"},
     "line 2: 'F' is a subroutine and cannot be used in an expression"},
    {{"EXTERNAL F", "X = F(1.0)", "CALL F(Y)"},
     "line 3: 'F' is a function, not a subroutine"},
    {{"SUBROUTINE S(F)", "EXTERNAL F", "CALL F(Y)", "X = F(1.0)"},
     "line 4: 'F' is a subroutine and cannot be used in an expression"},
    {{"SUBROUTINE S(F)", "X = F(1.0)", "CALL T(F)", "CALL F(Y)"},
     "line 4: 'F' is a function, not a subroutine"},
    {{"CALL F(F(1.0))"},
     "line 1: 'F' is a subroutine and cannot be used in an expression"},
    {{"H(X) = F(X)", "CALL F(1.0)"},
     "line 2: 'F' is a function, not a subroutine"},
    {{"F(X) = X", "CALL F(1.0)"},
     "line 2: 'F' is a function, not a subroutine"},
    // intrinsics too; a CALL alone calls a user's subroutine
    {{"X = SECOND()", "CALL SECOND(Y)"},
     "line 2: 'SECOND' is a function, not a subroutine"},
    {{"CALL SECOND(Y)", "X = SECOND()"},
     "line 2: 'SECOND' is a subroutine and cannot be used in an expression"},
    {{"X = SIN(1.0)", "CALL SIN(Y)"},
     "line 2: 'SIN' is a function, not a subroutine"},
    {{"INTRINSIC SIN", "CALL SIN(Y)"},
     "line 2: 'SIN' is a function, not a subroutine"},
    {{"CALL SIN(Y)", "CALL ABS"}, ""},
    // a typed name is a function
    {{"REAL F", "CALL F(Y)"},
     "line 2: 'F' has a type, so it is a function, not a subroutine"},
    {{"SUBROUTINE S(F)", "INTEGER F", "CALL F(Y)"},
     "line 3: 'F' has a type, so it is a function, not a subroutine"},
    {{"IMPLICIT INTEGER (F)", "CALL F(Y)"}, ""},
    // variables
    {{"X = G", "CALL G"}, "line 2: 'G' is a variable, not a subroutine"},
    {{"G = 1", "CALL G"}, "line 2: 'G' is a variable, not a subroutine"},
    {{"DIMENSION G(3)", "CALL G"},
     "line 2: 'G' is a variable, not a subroutine"},
    {{"COMMON /B/ G", "CALL G"},
     "line 2: 'G' is a variable, not a subroutine"},
    {{"SAVE G", "CALL G"}, "line 2: 'G' is a variable, not a subroutine"},
    {{"DATA G /1.0/", "CALL G"},
     "line 2: 'G' is a variable, not a subroutine"},
    {{"PARAMETER (G = 1.0)", "CALL G"},
     "line 2: 'G' is a PARAMETER, not a subroutine"},
    {{"CALL F", "F = 1"}, "line 2: 'F' is a procedure, not a variable"},
    {{"CALL F", "READ (5, *) F"},
     "line 2: 'F' is a subroutine and cannot be used in an expression"},
    {{"CALL F", "DO 1 F = 1, 2", "    1 CONTINUE"},
     "line 2: 'F' is not a variable"},
    {{"CALL L", "IF (L) 1, 1, 1", "    1 CONTINUE"},
     "line 2: 'L' is a subroutine and cannot be used in an expression"},
    {{"X = F(1.0)", "Y = F"},
     "line 2: procedure 'F' requires an argument list"},
    {{"X = SIN(1.0)", "SIN = 2"},
     "line 2: 'SIN' is a procedure, not a variable"},
    // either may be passed as an argument
    {{"EXTERNAL F", "CALL T(F)", "CALL F(Y)", "CALL G", "CALL T(G)",
      "CALL T(H)", "X = H(1.0)", "CALL T(H)", "CALL F(F)"}, ""},
    // a statement function may be defined after a reference to its name
    {{"H(X) = F(X)", "F(X) = X", "Y = H(1.0) + F(2.0)"}, ""},
    {{"H(X) = SIN(X)", "DIMENSION SIN(3)"}, ""},
    // gfortran: "'x' argument of 'sin' intrinsic at (1) must be REAL"
    {{"H(X) = SIN(X)", "DIMENSION SIN(3)", "SIN(1) = 1"},
     "line 3: 'SIN' is a procedure, not a variable"},
    {{"INTERFACE", "SUBROUTINE F(X)", "END SUBROUTINE", "END INTERFACE",
      "CALL F(1.0)", "CALL T(F)"}, ""},
    {{"INTERFACE", "SUBROUTINE F(X)", "END SUBROUTINE", "END INTERFACE",
      "X = F(1.0)"},
     "line 5: 'F' is a subroutine and cannot be used in an expression"},
    // the names of other units are their own
    {{"SUBROUTINE S(F)", "X = F(1.0)", "END", "SUBROUTINE T(F)",
      "CALL F"}, ""},
  });
}

// An ENTRY may introduce a dummy procedure, EXTERNAL, called or referenced
// before it (gfortran -std=legacy accepts), but not one passed as a typed
// name.
TEST_F(ParserOrderTest, EntryDummyProcedures) {
  expect_errors({
    {{"SUBROUTINE S(A)", "EXTERNAL B", "RETURN", "ENTRY E(B)", "CALL B",
      "RETURN", "ENTRY F(B)"}, ""},
    {{"SUBROUTINE S(B)", "EXTERNAL B", "RETURN", "ENTRY E(B)", "CALL B"},
     ""},
    {{"SUBROUTINE S(A)", "REAL B", "EXTERNAL B", "X = B(1.0)", "RETURN",
      "ENTRY E(B)", "X = B(2.0)"}, ""},
    {{"SUBROUTINE S(A)", "EXTERNAL B", "CALL T(B)", "RETURN", "ENTRY E(B)"},
     ""},
    {{"SUBROUTINE S(A)", "CALL T(B)", "RETURN", "ENTRY E(B)", "CALL B"}, ""},
    {{"FUNCTION F(A)", "EXTERNAL B", "F = B(2.0)", "RETURN", "ENTRY E(B)",
      "E = B(1.0)"}, ""},
    {{"SUBROUTINE S(A)", "CHARACTER*(*) B", "EXTERNAL B", "PRINT *, B(1)",
      "RETURN", "ENTRY E(B)"}, ""},
    {{"SUBROUTINE S(A)", "INTERFACE", "SUBROUTINE B(X)", "END SUBROUTINE",
      "END INTERFACE", "CALL T(B)", "RETURN", "ENTRY E(B)", "CALL B(1.0)"},
     ""},
    // the dummy is no global name, also in references before the ENTRY
    {{"SUBROUTINE S(A)", "EXTERNAL B", "CALL B(1)", "RETURN", "ENTRY E(B)",
      "END", "FUNCTION B(X)", "B = 1"}, ""},
    {{"SUBROUTINE S(A)", "CALL B(1)", "RETURN", "ENTRY E(B)", "END",
      "BLOCK DATA", "COMMON /B/ X"}, ""},
    {{"SUBROUTINE S(A)", "CALL C(1)", "RETURN", "ENTRY E(B)", "END",
      "FUNCTION C(X)", "C = 1"},
     "line 2: 'C' is a FUNCTION of this file, not a subroutine"},
    {{"SUBROUTINE S(A)", "INTRINSIC SIN", "RETURN", "ENTRY E(SIN)"},
     "line 4: 'SIN' cannot be a dummy argument of ENTRY 'E'"},
    {{"SUBROUTINE S(A)", "RETURN", "ENTRY E(B)", "RETURN", "ENTRY F(E)"},
     "line 5: 'E' cannot be a dummy argument of ENTRY 'F'"},
    {{"SUBROUTINE S(A)", "REAL B", "EXTERNAL B", "CALL T(B)", "RETURN",
      "ENTRY E(B)"}, "line 6: variable 'B' is used before the ENTRY "
     "statement in which it is a dummy argument"},
    {{"SUBROUTINE S(A)", "EXTERNAL B", "X = B(1.0)", "CALL T(B)", "RETURN",
      "ENTRY E(B)"}, "line 6: variable 'B' is used before the ENTRY "
     "statement in which it is a dummy argument"},
    {{"SUBROUTINE S(A)", "CALL T(B)", "RETURN", "ENTRY E(B)", "X = B(1.0)"},
     "line 4: variable 'B' is used before the ENTRY statement in which it "
     "is a dummy argument"},
    {{"SUBROUTINE S(A)", "X = B", "RETURN", "ENTRY E(B)", "CALL B"},
     "line 5: 'B' is a variable, not a subroutine"},
  });
}

// F(...) is no function after F has been used as a variable (gfortran:
// "Unclassifiable statement", "PROCEDURE attribute conflicts ...").
TEST_F(ParserOrderTest, VariableThenFunctionReference) {
  const std::string f = "'F' is a variable, not a function or array";
  const std::string two = "line 2: " + f;
  expect_errors({
    {{"F = 1", "X = F(1.0)"}, two},
    {{"X = F", "X = F(1.0)"}, two},
    {{"READ *, F", "X = F(1.0)"}, two},
    {{"DO 1 F = 1, 2", "X = F(1.0)", "    1 CONTINUE"}, two},
    {{"COMMON F", "X = F(1.0)"}, two},
    {{"SAVE F", "X = F(1.0)"}, two},
    {{"DATA F /1.0/", "X = F(1.0)"}, two},
    {{"EQUIVALENCE (F, G)", "X = F(1.0)"}, two},
    {{"X = SIN(F)", "X = F(1.0)"}, two},
    {{"H(X) = X + F", "X = F(1.0)"}, two},
    {{"F = F(1.0)"}, "line 1: " + f},
    {{"X = F + F(1.0)"}, "line 1: " + f},
    {{"PARAMETER (F = 1.0)", "X = F(1.0)"},
     "line 2: 'F' is a PARAMETER, not a function or array"},
    // intrinsics too
    {{"LEN = 2", "I = LEN('A')"},
     "line 2: 'LEN' is a variable, not a function or array"},
    {{"SCAN = 2", "I = SCAN('A', 'B')"},
     "line 2: 'SCAN' is a variable, not a function or array"},
    // a name only passed or typed is still open
    {{"CALL T(F)", "X = F(1.0)"}, ""},
    {{"REAL F", "X = F(1.0)", "CALL T(F)"}, ""},
    {{"MAX = 1", "SUM = 0", "SUM = SUM + MAX", "CALL T(SUM, INDEX)"}, ""},
    // the dummy of a statement function is another name
    {{"H(F) = F + 1", "X = H(1.0)"}, ""},
    {{"H(F) = 1.0", "X = F(1.0)"}, ""},
  });
}

// A reference in a statement function body or a specification expression
// makes the name a function like one in an executable statement.
TEST_F(ParserOrderTest, FunctionReferenceInSpecifications) {
  expect_errors({
    {{"P(X) = F(X)", "F = 1"},
     "line 2: 'F' is a procedure, not a variable"},
    {{"P(X) = F(X)", "CALL F"}, "line 2: 'F' is a function, not a subroutine"},
    {{"P(X) = F(X)", "Y = F"},
     "line 2: procedure 'F' requires an argument list"},
    {{"DIMENSION A(MAX(1, 2))", "MAX = 1"},
     "line 2: 'MAX' is a procedure, not a variable"},
    {{"DIMENSION A(MAX(1, 2))", "CALL MAX"},
     "line 2: 'MAX' is a function, not a subroutine"},
    {{"CHARACTER*(MAX(1, 2)) C", "MAX = 1"},
     "line 2: 'MAX' is a procedure, not a variable"},
    {{"PARAMETER (I = MAX(1, 2))", "COMMON MAX"},
     "line 2: procedure 'MAX' cannot appear in COMMON"},
    {{"P(X) = F(X)", "F(X) = X", "Y = P(1.0) + F(2.0)"}, ""},
    {{"P(X) = F(X)", "EXTERNAL F", "CALL T(F)"}, ""},
    {{"P(X) = F(X)", "REAL F"}, ""},
    {{"DIMENSION A(MAX(1, 2))", "INTEGER MAX", "I = MAX(1, 2)"}, ""},
    {{"DIMENSION A(MAX(1, 2))", "INTRINSIC MAX"}, ""},
  });
}

// The bare argument of an intrinsic is a value, but may still become an
// array or a PARAMETER; one whose type is settled also a procedure.
TEST_F(ParserOrderTest, BareIntrinsicArgument) {
  expect_errors({
    {{"P(X) = SIN(A)", "PARAMETER (A = 1.0)"}, ""},
    {{"P(X) = KIND(A)", "DIMENSION A(3)"}, ""},
    {{"CHARACTER*3 C", "PARAMETER (N = LEN(C))", "DIMENSION C(N)",
      "C(3) = 'ABC'"}, ""},
    {{"REAL F", "PARAMETER (K = KIND(F))", "X = F(1.0)"}, ""},
    {{"PARAMETER (K = KIND(K))"}, ""},
    {{"PARAMETER (K = KIND(F))", "X = F(1.0)"}, ""},
    {{"PARAMETER (K = KIND(X))", "DOUBLE PRECISION X"},
     "line 2: 'X' already has the implicit type REAL from an earlier use; "
     "declare it DOUBLE PRECISION before that"},
    {{"P(X) = SIN(A)", "CALL A"},
     "line 2: 'A' is a variable, not a subroutine"},
    {{"P(X) = SIN(A)", "EXTERNAL A"}, "line 2: 'A' cannot be EXTERNAL"},
    {{"EXTERNAL F", "X = SIN(F)"},
     "line 2: procedure 'F' requires an argument list"},
  });
}

// ABS, INT, INT2, INT8 and RANGE take the name of an EXTERNAL procedure with
// no type that the unit has not referenced (gfortran).
TEST_F(ParserOrderTest, ExternalNameAsIntrinsicArgument) {
  auto needs_list = [](int line, const std::string& name) {
    return "line " + std::to_string(line) + ": procedure '" + name +
           "' requires an argument list";
  };
  expect_errors({
    {{"EXTERNAL F", "X = ABS(F)", "I = INT(F) + INT8(F) + RANGE(F)"}, ""},
    {{"EXTERNAL F", "REAL F", "I = LOC(F)"}, ""},
    {{"Y = F(1.0)", "X = ABS(F)"}, needs_list(2, "F")},
    {{"REAL F", "EXTERNAL F", "X = ABS(F)"}, needs_list(3, "F")},
    {{"EXTERNAL F", "Y = F(1.0)", "I = RANGE(F)"}, needs_list(3, "F")},
    {{"INTRINSIC SIN", "X = ABS(SIN)"}, needs_list(2, "SIN")},
    {{"X = INT(F)", "Y = F(1.0)"},
     "line 2: 'F' is a variable, not a function or array"},
    {{"IMPLICIT NONE", "INTEGER I", "EXTERNAL F", "I = INT(F)"},
     "line 4: function 'F' has no IMPLICIT type"},
  });
}

// The name of a FUNCTION is its result, not storage of its own (gfortran:
// "PROCEDURE attribute conflicts with SAVE attribute in 'f'").
TEST_F(ParserOrderTest, FunctionNameIsNoStorage) {
  const std::string f = "line 2: 'F' is the name of the FUNCTION and cannot ";
  expect_errors({
    {{"FUNCTION F(X)", "SAVE F", "F = 1"}, f + "be saved"},
    {{"FUNCTION F(X)", "COMMON F", "F = 1"}, f + "appear in COMMON"},
    {{"FUNCTION F(X)", "DATA F /1/", "F = 1"}, f + "appear in DATA"},
    {{"REAL FUNCTION F(X)", "EQUIVALENCE (F, G)", "F = 1"},
     f + "appear in EQUIVALENCE"},
    {{"FUNCTION F(X)", "F(Y) = Y + 1"}, f + "be a statement function"},
    {{"FUNCTION F(X)", "PARAMETER (F = 1.0)"}, f + "be a PARAMETER"},
    {{"FUNCTION F(X)", "EXTERNAL F"}, f + "be EXTERNAL"},
    {{"FUNCTION F(X)", "EQUIVALENCE (E, G)", "F = 1", "ENTRY E(X)"},
     "line 4: ENTRY name 'E' cannot be in EQUIVALENCE"},
    {{"FUNCTION F(X)", "REAL F", "SAVE", "SAVE G", "COMMON H", "F = 1"}, ""},
  });
}

// A procedure is no variable in a later specification or DATA statement and
// the reverse.
TEST_F(ParserOrderTest, ProcedureAndStorageConflicts) {
  expect_errors({
    {{"CALL F", "DATA F /1.0/"}, "line 2: procedure 'F' cannot appear in DATA"},
    {{"X = F(1.0)", "DATA F /1.0/"},
     "line 2: procedure 'F' cannot appear in DATA"},
    {{"EQUIVALENCE (G, H)", "CALL G"},
     "line 2: 'G' is a variable, not a subroutine"},
    {{"EQUIVALENCE (G, H)", "EXTERNAL G"}, "line 2: 'G' cannot be EXTERNAL"},
    {{"EQUIVALENCE (G, H)", "G(X) = X"},
     "line 2: 'G' is a variable, not a statement function or array"},
    {{"F(X) = X", "COMMON F"},
     "line 2: procedure 'F' cannot appear in COMMON"},
    {{"F(X) = X", "F(Y) = Y"},
     "line 2: 'F' is a statement function, not a variable"},
    {{"P(X) = F(X)", "PARAMETER (F = 1.0)"},
     "line 2: PARAMETER 'F' must not be a procedure"},
    {{"H(X) = X + A", "PARAMETER (A = 1.0)"},
     "line 2: PARAMETER 'A' must not be a variable"},
    {{"H(F) = F(1.0)"},
     "line 1: statement function dummy argument 'F' cannot be referenced as "
     "a function"},
    {{"EXTERNAL F", "H(F) = F(1.0)"},
     "line 2: statement function dummy argument 'F' cannot be referenced as "
     "a function"},
    {{"H(X) = X", "DATA X /1.0/", "X = X + 1"}, ""},
    {{"EQUIVALENCE (F, G)", "DIMENSION F(3)", "CALL T(F)"}, ""},
  });
}

// gfortran: "Global name 'f' at (1) is already being used as a FUNCTION at
// (2)", for a name the file does not define.
TEST_F(ParserOrderTest, UndefinedNameIsFunctionOrSubroutine) {
  const std::string as_function =
      "line 4: global name 'F' is already being used as a FUNCTION at line 1";
  expect_errors({
    {{"X = F(1.0)", "END", "SUBROUTINE Q", "CALL F(1.0)"}, as_function},
    {{"CALL F(1.0)", "END", "SUBROUTINE Q", "X = F(1.0)"},
     "line 4: global name 'F' is already being used as a SUBROUTINE at "
     "line 1"},
    {{"P(X) = F(X)", "END", "SUBROUTINE Q", "CALL F(1.0)"}, as_function},
    // intrinsic functions are no global names, CALL SIN and EXTERNAL SIN are
    {{"X = SIN(1.0)", "END", "SUBROUTINE Q", "CALL SIN(1.0)"}, ""},
    {{"CALL SIN(1.0)", "END", "SUBROUTINE Q", "EXTERNAL SIN",
      "X = SIN(1.0)"},
     "line 5: global name 'SIN' is already being used as a SUBROUTINE at "
     "line 1"},
    {{"CALL FLUSH(6)", "END", "SUBROUTINE Q", "EXTERNAL FLUSH",
      "X = FLUSH(6)"}, ""},
    // nor are dummies and statement functions, also defined after the use
    {{"X = F(1.0)", "END", "SUBROUTINE Q(F)", "CALL F(1.0)"}, ""},
    {{"CALL F(1.0)", "END", "SUBROUTINE Q", "P(X) = F(X)", "F(X) = X"}, ""},
    // passing or declaring a name says nothing
    {{"EXTERNAL F", "CALL T(F)", "END", "SUBROUTINE Q", "X = F(1.0)", "END",
      "SUBROUTINE R", "CALL T(F)"}, ""},
  });
}

// A name passed without a type must be a procedure by the end of the unit.
TEST_F(ParserOrderTest, UntypedArgumentBecomesProcedure) {
  expect_errors({
    {{"IMPLICIT NONE", "CALL T(F)", "CALL F(1)"}, ""},
    {{"IMPLICIT NONE", "CALL F(1)", "CALL T(F)"}, ""},
    {{"IMPLICIT NONE", "CALL T(F)"},
     "line 2: symbol 'F' has no IMPLICIT type"},
    {{"IMPLICIT NONE", "CALL T(F)", "CALL T(F, G)", "CALL F(1)"},
     "line 3: symbol 'G' has no IMPLICIT type"},
    {{"IMPLICIT NONE", "CALL T((F))", "CALL F(1)"},
     "line 2: symbol 'F' has no IMPLICIT type"},
    {{"IMPLICIT NONE", "CALL T(F)", "END", "SUBROUTINE Q", "CALL F"},
     "line 2: symbol 'F' has no IMPLICIT type"},
  });
}

// gfortran: "Intrinsic 'derf' at (1) is not allowed as an actual argument",
// if the unit uses the name as the intrinsic; otherwise it is a variable.
TEST_F(ParserOrderTest, IntrinsicActualArguments) {
  auto rejected = [](int line, const std::string& name) {
    return "line " + std::to_string(line) + ": intrinsic '" + name +
           "' is not allowed as an actual argument";
  };
  expect_errors({
    {{"IMPLICIT NONE", "REAL X", "X = DERF(1D0)", "CALL T(DERF)"},
     rejected(4, "DERF")},
    {{"X = DERF(1D0)", "CALL T(DERF)"}, rejected(2, "DERF")},
    {{"CALL T(DERF)", "X = DERF(1D0)"}, rejected(2, "DERF")},
    {{"INTRINSIC MAX", "CALL T(MAX)"}, rejected(2, "MAX")},
    {{"P(X) = FLOAT(I)", "Y = T(FLOAT)"}, rejected(2, "FLOAT")},
    {{"REAL MAX", "I = MAX(1, 2)", "CALL T(MAX)"}, rejected(3, "MAX")},
    {{"CALL EXIT(1)", "CALL T(EXIT)"}, rejected(2, "EXIT")},
    {{"CALL T(DERF, MAX, FLOAT, EXIT)"}, ""},
    {{"INTEGER MAX", "MAX = 1", "CALL T(MAX)"}, ""},
    {{"INTRINSIC SIN, NINT", "CALL T(SIN, NINT)"}, ""},
    {{"IMPLICIT NONE", "REAL X", "X = SIN(1.0) + ZABS((1D0, 2D0))",
      "CALL T(SIN, ZABS)"}, ""},
    {{"EXTERNAL DERF", "X = DERF(1.0)", "CALL T(DERF)"}, ""},
    {{"DIMENSION DERF(3)", "X = DERF(1)", "CALL T(DERF)"}, ""},
  });
}

// A name used as a value, also as the bare argument of an intrinsic, is no
// ENTRY (gfortran: "'x' argument of 'kind' intrinsic must be a data entity").
TEST_F(ParserOrderTest, EntryNameUsedAsIntrinsicArgument) {
  const char* used = "line 3: ENTRY name 'E' is already used as a variable";
  expect_errors({
    {{"SUBROUTINE S(X)", "P(Q) = KIND(E)", "ENTRY E(X)"}, used},
    {{"FUNCTION S(X)", "P(Q) = SIN(E)", "ENTRY E(X)"}, used},
    {{"SUBROUTINE S(X)", "PARAMETER (K = KIND(E))", "ENTRY E(X)"}, ""},
    {{"SUBROUTINE S(X)", "P(Q) = LOC(E)", "ENTRY E(X)"}, ""},
  });
}

// The ENTRY of a FUNCTION may have the name of an intrinsic the unit
// referenced before it, and is the entry from there on.
TEST_F(ParserOrderTest, EntryNamedAsReferencedIntrinsic) {
  expect_errors({
    {{"FUNCTION G(I)", "G = RAND(I)", "RETURN", "ENTRY RAND(I)",
      "RAND = 1"}, ""},
    {{"FUNCTION G(X)", "G = 1", "RETURN", "ENTRY SIN(X)", "G = SIN(X)"},
     "line 5: 'SIN' cannot be called recursively from its own unit "
     "(RECURSIVE is not supported)"},
  });
}

// The type of a reference to a generic name whose functions differ in type
// depends on the arguments: it is left unknown, also if the generic name is
// that of one of the functions.
TEST_F(ParserOrderTest, OverloadedGenericFunctions) {
  auto interface = [](const std::string& generic) {
    return source({
      "IMPLICIT NONE", "INTERFACE " + generic, "CHARACTER*3 FUNCTION FC(X)",
      "REAL X", "END FUNCTION", "INTEGER FUNCTION FI(I)", "INTEGER I",
      "END FUNCTION", "END INTERFACE", "INTEGER K", "CHARACTER*4 C",
    });
  };
  for (const char* g : {"G", "FC"}) {
    const std::string ref = std::string(" = ") + g;
    EXPECT_EQ(error_of(interface(g) + source({
                  "K" + ref + "(1) + 1", "C" + ref + "(1.0) // 'A'",
                  "C" + ref + "(1.0)", "END"})),
              "") << g;
  }
  // functions that agree give the generic name their type
  expect_errors({
    {{"INTERFACE G", "REAL FUNCTION F(X)", "END FUNCTION", "END INTERFACE",
      "PRINT *, G(1.0) // 'A'"},
     "line 5: operands of operator '//' are REAL/CHARACTER*1"},
  });
}

} // namespace f77i
