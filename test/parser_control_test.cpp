#include <cstddef>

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

// Control flow statements (parser slice C). Expected acceptance and
// rejection come from gfortran -std=legacy -fsyntax-only.

namespace f77i {

using parser_test::sexpr;
using parser_test::source;

namespace {

struct ErrorCase {
  std::initializer_list<std::string> lines;
  const char* error;
};

// node as a T; a wrong node type fails the test through the exception
template <typename T>
const T* as(const ASTNode* node) {
  const T* out = dynamic_cast<const T*>(node);
  if (out == nullptr) throw std::runtime_error("unexpected node type");
  return out;
}

std::string labels(const std::vector<int>& list) {
  std::string out;
  for (int label : list)
    out += (out.empty() ? "" : ",") + std::to_string(label);
  return out;
}

} // namespace

struct ParserControlTest : ParserTest {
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

  const CmpStmt& parsed_body(std::initializer_list<std::string> lines) {
    mTree = parse(source(lines));
    return body(*mTree);
  }

  std::string printed() {
    std::ostringstream out;
    ASTPrinter().print(out, mTree.get());
    return out.str();
  }
};

// ============================================================
// Block IF
// ============================================================

TEST_F(ParserControlTest, BlockIfWithElseIfChain) {
  const CmpStmt& b = parsed_body({
    "LOGICAL L, M", "   10 IF (L) THEN", "X = 1", "   20 ELSE IF (M) THEN",
    "X = 2", "ELSEIF(.NOT. M)THEN", "   30 ELSE", "X = 3", "Y = 4",
    "   40 END IF", "END",
  });
  ASSERT_EQ(b.stmts.size(), 4u);
  const If* node = as<If>(b.stmts[2]);
  EXPECT_EQ(node->label, 10);
  ASSERT_EQ(node->conditions.size(), 3u);
  ASSERT_EQ(node->blocks.size(), 4u);
  EXPECT_EQ(sexpr(node->conditions[0]), "L");
  EXPECT_EQ(sexpr(node->conditions[2]), "(not M)");
  EXPECT_EQ(node->blocks[0].stmts.size(), 1u);
  EXPECT_EQ(node->blocks[1].label, 20);
  EXPECT_EQ(node->blocks[2].stmts.size(), 0u);
  EXPECT_EQ(node->blocks[3].label, 30);
  EXPECT_EQ(node->blocks[3].stmts.size(), 2u);
  // a labelled END IF is a branch target after the block
  EXPECT_EQ(as<Continue>(b.stmts[3])->label, 40);
}

TEST_F(ParserControlTest, NestedBlockIfs) {
  const CmpStmt& b = parsed_body({
    "LOGICAL L, M", "LOGICAL*1 L1", "IF (L) THEN", "IF (M) THEN", "X = 1",
    "ELSE", "IF (L) X = 2", "END IF", "END IF", "IF (L1) THEN", "END IF",
    "END",
  });
  const If* outer = as<If>(b.stmts[3]);
  ASSERT_EQ(outer->blocks.size(), 1u);
  const If* inner = as<If>(outer->blocks[0].stmts.at(0));
  ASSERT_EQ(inner->blocks.size(), 2u);
  const If* logical = as<If>(inner->blocks[1].stmts.at(0));
  EXPECT_EQ(logical->blocks.size(), 1u);
}

TEST_F(ParserControlTest, BlockIfErrors) {
  expect_errors({
    {{"IF (I) THEN", "END IF"},
     "line 1: IF condition must be LOGICAL, not INTEGER"},
    {{"CHARACTER C", "IF (C) THEN", "END IF"},
     "line 2: IF condition must be LOGICAL, not CHARACTER*1"},
    {{"LOGICAL L", "IF (L) THEN", "ELSE IF (X) THEN", "END IF"},
     "line 3: ELSE IF condition must be LOGICAL, not REAL"},
    {{"ELSE"}, "line 1: ELSE without a matching IF THEN"},
    {{"END IF"}, "line 1: END IF without a matching IF THEN"},
    {{"LOGICAL L", "ELSE IF (L) THEN"},
     "line 2: ELSE IF without a matching IF THEN"},
    {{"LOGICAL L", "IF (L) THEN", "ELSE", "ELSE", "END IF"},
     "line 4: second ELSE in the IF block at line 2"},
    {{"LOGICAL L", "IF (L) THEN", "ELSE", "ELSE IF (L) THEN", "END IF"},
     "line 4: ELSE IF after the ELSE of the IF block at line 2"},
    {{"LOGICAL L", "IF (L) THEN", "X = 1"},
     "line 4: the IF block at line 2 is not closed before END (missing "
     "END IF)"},
    {{"LOGICAL L", "IF (L) THEN", "ELSE IF (L) X = 1", "END IF"},
     "line 3: expected THEN, found 'X'"},
    {{"LOGICAL L", "IF (L) THEN", "ELSE X", "END IF"},
     "line 3: unexpected 'X'"},
    {{"LOGICAL L", "IF (L) THEN", "END IF X"}, "line 3: unexpected 'X'"},
    {{"IF L THEN", "END IF"}, "line 1: expected '(', found 'LTHEN'"},
  });
}

// ============================================================
// Logical and arithmetic IF
// ============================================================

TEST_F(ParserControlTest, LogicalIfConsequents) {
  const CmpStmt& b = parsed_body({
    "SUBROUTINE S(L, *)", "LOGICAL L", "DIMENSION A(3)", "IF (L) X = 1",
    "IF (L) A(2) = 1", "   10 IF (L) GO TO 10", "IF (L) GO TO (10, 20), I",
    "IF (L) GO TO J", "IF (L) ASSIGN 10 TO J", "IF (L) CALL T(*10)",
    "IF (L) STOP", "IF (L) PAUSE", "IF (L) CONTINUE", "IF (L) RETURN 1",
    "IF (L) IF (X) 10, 20, 20", "   20 IF (L) THEN = 1", "IF (L) IF = 2",
    "END",
  });
  ASSERT_EQ(b.stmts.size(), 16u);
  const If* go = as<If>(b.stmts[4]);
  EXPECT_EQ(go->label, 10);
  ASSERT_EQ(go->blocks.at(0).stmts.size(), 1u);
  const Goto* target = as<Goto>(go->blocks[0].stmts[0]);
  EXPECT_EQ(target->label, kInvalidLabel);
  EXPECT_EQ(labels(target->labels), "10");
  as<ComputedGoto>(as<If>(b.stmts[5])->blocks[0].stmts[0]);
  as<ArithIf>(as<If>(b.stmts[13])->blocks[0].stmts[0]);
  const Assign* then = as<Assign>(as<If>(b.stmts[14])->blocks[0].stmts[0]);
  EXPECT_EQ(sexpr(then->variable), "THEN");
  EXPECT_EQ(as<If>(b.stmts[14])->label, 20);
}

TEST_F(ParserControlTest, LogicalIfForbiddenConsequents) {
  expect_errors({
    {{"LOGICAL L", "IF (L) IF (L) X = 1"},
     "line 2: logical IF statement not allowed in a logical IF"},
    {{"LOGICAL L", "IF (L) DO 10 I = 1, 2", "   10 CONTINUE"},
     "line 2: DO statement not allowed in a logical IF"},
    {{"LOGICAL L", "IF (L) DO WHILE (L)", "END DO"},
     "line 2: 'DO' statement not allowed in a logical IF"},
    {{"LOGICAL L", "IF (L) END"},
     "line 2: 'END' statement not allowed in a logical IF"},
    {{"LOGICAL L", "IF (L) THEN", "IF (L) END IF", "END IF"},
     "line 3: 'ENDIF' statement not allowed in a logical IF"},
    {{"LOGICAL L", "IF (L) THEN", "IF (L) ELSE", "END IF"},
     "line 3: 'ELSE' statement not allowed in a logical IF"},
    {{"LOGICAL L", "IF (L) INTEGER K"},
     "line 2: 'INTEGER' statement not allowed in a logical IF"},
    {{"LOGICAL L", "IF (L) DATA X /1.0/"},
     "line 2: 'DATA' statement not allowed in a logical IF"},
    {{"SUBROUTINE S(L)", "LOGICAL L", "IF (L) ENTRY E"},
     "line 3: 'ENTRY' statement not allowed in a logical IF"},
    {{"LOGICAL L", "IF (L)"},
     "line 2: logical IF without a statement after its condition"},
    {{"IF (I) X = 1"}, "line 1: IF condition must be LOGICAL, not INTEGER"},
    {{"LOGICAL L", "IF (L) FORMAT (I5)"},
     "line 2: 'FORMAT' statement not allowed in a logical IF"},
  });
}

TEST_F(ParserControlTest, ArithmeticIf) {
  const CmpStmt& b = parsed_body({
    "INTEGER*2 K", "DOUBLE PRECISION D", "IF (X - 1.0) 10, 010, 00020",
    "IF (K) 10, 10, 20", "   10 IF (D) 20, 20, 20", "   20 CONTINUE", "END",
  });
  const ArithIf* node = as<ArithIf>(b.stmts[2]);
  EXPECT_EQ(sexpr(node->expr), "(- X 1.0)");
  EXPECT_EQ(node->labels[0], 10);
  EXPECT_EQ(node->labels[1], 10);
  EXPECT_EQ(node->labels[2], 20);
  EXPECT_EQ(as<ArithIf>(b.stmts[4])->label, 10);
  expect_errors({
    {{"COMPLEX C", "IF (C) 10, 10, 10", "   10 CONTINUE"},
     "line 2: arithmetic IF expression must be INTEGER, REAL or DOUBLE "
     "PRECISION, not COMPLEX"},
    {{"LOGICAL L", "IF (L) 10, 10, 10", "   10 CONTINUE"},
     "line 2: arithmetic IF expression must be INTEGER, REAL or DOUBLE "
     "PRECISION, not LOGICAL"},
    {{"IF (I) 10, 20", "   10 CONTINUE", "   20 CONTINUE"},
     "line 1: expected ',', found end of statement"},
    {{"IF (I) 10, 10, 10, 10", "   10 CONTINUE"}, "line 1: unexpected ','"},
    {{"IF (I) 0, 10, 10", "   10 CONTINUE"},
     "line 1: invalid statement label '0'"},
    {{"IF (I) 100000, 10, 10", "   10 CONTINUE"},
     "line 1: invalid statement label '100000'"},
    {{"IF (I) 10, J, 10", "   10 CONTINUE"},
     "line 1: expected a statement label, found 'J'"},
  });
}

// ============================================================
// GO TO and ASSIGN
// ============================================================

TEST_F(ParserControlTest, GotoForms) {
  const CmpStmt& b = parsed_body({
    "GO TO 10", "GOTO 00010", "GOTO (10, 20), I + 1", "GO TO (10) I",
    "ASSIGN 20 TO J", "GO TO J", "GO TO J, (10, 20)", "GOTO J (10, 20, 10)",
    "GOTO J, (20)", "   10 CONTINUE", "   20 CONTINUE", "END",
  });
  const Goto* plain = as<Goto>(b.stmts[0]);
  EXPECT_EQ(plain->var, nullptr);
  EXPECT_EQ(labels(plain->labels), "10");
  EXPECT_EQ(labels(as<Goto>(b.stmts[1])->labels), "10");
  const ComputedGoto* computed = as<ComputedGoto>(b.stmts[2]);
  EXPECT_EQ(labels(computed->labels), "10,20");
  EXPECT_EQ(sexpr(computed->index), "(+ I 1)");
  EXPECT_EQ(labels(as<ComputedGoto>(b.stmts[3])->labels), "10");
  const AssignLabel* assign = as<AssignLabel>(b.stmts[4]);
  EXPECT_EQ(assign->target, 20);
  EXPECT_EQ(sexpr(assign->variable), "J");
  const Goto* assigned = as<Goto>(b.stmts[5]);
  EXPECT_EQ(sexpr(assigned->var), "J");
  EXPECT_TRUE(assigned->labels.empty());
  // the lexer reads "(10, 20)" after a comma as a complex constant
  EXPECT_EQ(labels(as<Goto>(b.stmts[6])->labels), "10,20");
  EXPECT_EQ(labels(as<Goto>(b.stmts[7])->labels), "10,20,10");
  EXPECT_EQ(labels(as<Goto>(b.stmts[8])->labels), "20");
}

TEST_F(ParserControlTest, GotoErrors) {
  expect_errors({
    {{"GOTO 0"}, "line 1: invalid statement label '0'"},
    {{"GOTO 100000"}, "line 1: invalid statement label '100000'"},
    {{"GOTO"},
     "line 1: expected a statement label, '(' or a variable after GO TO"},
    {{"GOTO (10, 20), X", "   10 CONTINUE", "   20 CONTINUE"},
     "line 1: computed GO TO index must be INTEGER, not REAL"},
    {{"GOTO (), I"}, "line 1: expected a statement label, found ')'"},
    {{"GOTO (10, 20)", "   10 CONTINUE", "   20 CONTINUE"},
     "line 1: unexpected end of statement"},
    {{"GOTO (10, J), I", "   10 CONTINUE"},
     "line 1: expected a statement label, found 'J'"},
    {{"GOTO X"},
     "line 1: assigned GO TO needs a scalar INTEGER variable, not 'X'"},
    {{"DIMENSION J(2)", "GOTO J(1)"},
     "line 2: assigned GO TO needs a scalar INTEGER variable, not 'J'"},
    {{"PARAMETER (N = 10)", "GOTO N", "   10 CONTINUE"},
     "line 2: assigned GO TO needs a scalar INTEGER variable, not 'N'"},
    {{"ASSIGN 10 TO I", "GOTO I, (0, 10)", "   10 CONTINUE"},
     "line 2: expected a statement label, found '0'"},
    {{"ASSIGN 10 TO I", "GOTO I, (1.0, 2.0)", "   10 CONTINUE"},
     "line 2: expected a statement label, found '1.0'"},
    {{"GOTO I + 1"}, "line 1: unexpected '+'"},
    // gfortran: Variable 'i' has not been assigned a target label
    {{"SUBROUTINE S(I)", "GOTO I"},
     "line 2: variable 'I' of an assigned GO TO is never given a label by "
     "ASSIGN"},
    {{"INTEGER*2 K", "GOTO K, (10)", "   10 CONTINUE"},
     "line 2: variable 'K' of an assigned GO TO is never given a label by "
     "ASSIGN"},
  });
  // the ASSIGN may follow the GO TO
  EXPECT_EQ(error_of(source({"   10 GOTO I", "ASSIGN 10 TO I", "END"})), "");
}

TEST_F(ParserControlTest, AssignTargetMustBeDefaultInteger) {
  EXPECT_EQ(error_of(source({"SUBROUTINE S(I)", "ASSIGN 10 TO I",
                             "   10 FORMAT (I5)", "END"})), "");
  EXPECT_EQ(error_of(source({"FUNCTION IF1(X)", "ASSIGN 10 TO IF1",
                             "   10 CONTINUE", "END"})), "");
  expect_errors({
    {{"ASSIGN 10 TO X", "   10 CONTINUE"},
     "line 1: ASSIGN needs a scalar default INTEGER variable, not 'X'"},
    {{"INTEGER*2 K", "ASSIGN 10 TO K", "   10 CONTINUE"},
     "line 2: ASSIGN needs a scalar default INTEGER variable, not 'K'"},
    {{"DIMENSION J(2)", "ASSIGN 10 TO J(1)", "   10 CONTINUE"},
     "line 2: ASSIGN needs a scalar default INTEGER variable, not 'J'"},
    {{"PARAMETER (N = 1)", "ASSIGN 10 TO N", "   10 CONTINUE"},
     "line 2: ASSIGN needs a scalar default INTEGER variable, not 'N'"},
    {{"EXTERNAL K", "ASSIGN 10 TO K", "   10 CONTINUE"},
     "line 2: ASSIGN needs a scalar default INTEGER variable, not 'K'"},
    {{"ASSIGN 0 TO I"}, "line 1: invalid statement label '0'"},
    {{"ASSIGN 10 I", "   10 CONTINUE"}, "line 1: expected TO, found 'I'"},
    // blanks are insignificant: J TO I is the name JTOI (ADR-043)
    {{"ASSIGN J TO I"},
     "line 1: expected a statement label, found 'JTOI'"},
  });
  // keyword-named variables stay assignable
  EXPECT_EQ(error_of(source({"ASSIGN = 1", "GOTO = 2", "PAUSE = 3",
                             "END"})), "");
}

// ============================================================
// DO loops
// ============================================================

TEST_F(ParserControlTest, LabelledDoLoops) {
  const CmpStmt& b = parsed_body({
    "    5 DO 10 I = 1, 10", "X = I", "   10 CONTINUE",
    "DO 20, X = 1.0, 2.0, 0.5", "   20 Y = X + 1", "END",
  });
  ASSERT_EQ(b.stmts.size(), 2u);
  const Do* loop = as<Do>(b.stmts[0]);
  EXPECT_EQ(loop->label, 5);
  EXPECT_EQ(loop->terminal, 10);
  EXPECT_EQ(sexpr(loop->variable), "I");
  EXPECT_EQ(sexpr(loop->first), "1");
  EXPECT_EQ(sexpr(loop->last), "10");
  EXPECT_EQ(loop->step, nullptr);
  // the terminal statement is the last statement of the body
  ASSERT_EQ(loop->body.stmts.size(), 2u);
  EXPECT_EQ(as<Continue>(loop->body.stmts[1])->label, 10);
  const Do* real = as<Do>(b.stmts[1]);
  EXPECT_EQ(sexpr(real->step), "0.5");
  EXPECT_EQ(as<Assign>(real->body.stmts.at(0))->label, 20);
}

// A shared terminal belongs to the innermost loop; every loop it ends
// closes.
TEST_F(ParserControlTest, SharedDoTerminal) {
  const CmpStmt& b = parsed_body({
    "DO 10 I = 1, 2", "DO 10 J = 1, 2", "DO 10 K = 1, 2", "   10 X = X + 1",
    "Y = 1", "END",
  });
  ASSERT_EQ(b.stmts.size(), 2u);
  const Do* i = as<Do>(b.stmts[0]);
  ASSERT_EQ(i->body.stmts.size(), 1u);
  const Do* j = as<Do>(i->body.stmts[0]);
  ASSERT_EQ(j->body.stmts.size(), 1u);
  const Do* k = as<Do>(j->body.stmts[0]);
  ASSERT_EQ(k->body.stmts.size(), 1u);
  EXPECT_EQ(as<Assign>(k->body.stmts[0])->label, 10);
  as<Assign>(b.stmts[1]);
}

TEST_F(ParserControlTest, BlockDoLoops) {
  const CmpStmt& b = parsed_body({
    "LOGICAL L", "DO I = 1, 10", "X = I", "END DO", "DO, J = 1, 2",
    "ENDDO", "DO 10 K = 1, 2", "   10 END DO", "DO M = 1, 2", "   20 END DO",
    "DO WHILE (L)", "END DO", "DO 30 WHILE (I .LT. 10)", "   30 CONTINUE",
    "DO 40, WHILE (L)", "DO N = 1, 2", "END DO", "   40 END DO",
    "DO 50 I = 1, 2", "DO 50 J = 1, 2", "   50 END DO", "END",
  });
  ASSERT_EQ(b.stmts.size(), 9u);
  const Do* block = as<Do>(b.stmts[1]);
  EXPECT_EQ(block->terminal, kInvalidLabel);
  EXPECT_EQ(block->body.stmts.size(), 1u);
  // a labelled END DO is a Continue ending the body
  const Do* labelled = as<Do>(b.stmts[3]);
  EXPECT_EQ(labelled->terminal, 10);
  EXPECT_EQ(as<Continue>(labelled->body.stmts.at(0))->label, 10);
  EXPECT_EQ(as<Continue>(as<Do>(b.stmts[4])->body.stmts.at(0))->label, 20);
  const DoWhile* loop = as<DoWhile>(b.stmts[5]);
  EXPECT_EQ(sexpr(loop->condition), "L");
  EXPECT_EQ(loop->terminal, kInvalidLabel);
  EXPECT_EQ(as<DoWhile>(b.stmts[6])->terminal, 30);
  const DoWhile* outer = as<DoWhile>(b.stmts[7]);
  ASSERT_EQ(outer->body.stmts.size(), 2u);
  as<Do>(outer->body.stmts[0]);
}

// gfortran accepts arithmetic IF, any logical IF and DATA as the terminal
// statement, and rejects GO TO (all forms), RETURN, STOP, PAUSE, END, DO
// and the block IF statements.
TEST_F(ParserControlTest, DoTerminalStatements) {
  EXPECT_EQ(error_of(source({
    "SUBROUTINE S(L)", "LOGICAL L", "DO 10 I = 1, 2", "   10 CALL T",
    "DO 20 I = 1, 2", "   20 ASSIGN 20 TO J", "DO 30 I = 1, 2",
    "   30 IF (I) 40, 40, 40", "   40 CONTINUE", "DO 50 I = 1, 2",
    "   50 IF (L) GOTO 40", "DO 60 I = 1, 2", "   60 IF (L) RETURN",
    "DO 70 I = 1, 2", "   70 IF (L) STOP", "DO 80 I = 1, 2",
    "   80 DATA X /1.0/", "END",
  })), "");
  expect_errors({
    {{"DO 10 I = 1, 10", "   10 GOTO 20", "   20 CONTINUE"},
     "line 2: GO TO statement cannot terminate a DO loop"},
    {{"DO 10 I = 1, 10", "   10 GOTO (20, 20), I", "   20 CONTINUE"},
     "line 2: GO TO statement cannot terminate a DO loop"},
    {{"SUBROUTINE S", "DO 10 I = 1, 10", "   10 RETURN"},
     "line 3: RETURN statement cannot terminate a DO loop"},
    {{"DO 10 I = 1, 10", "   10 STOP"},
     "line 2: STOP statement cannot terminate a DO loop"},
    {{"DO 10 I = 1, 10", "   10 PAUSE"},
     "line 2: PAUSE statement cannot terminate a DO loop"},
    {{"DO 10 I = 1, 10", "   10 DO 20 J = 1, 2", "   20 CONTINUE"},
     "line 2: DO statement cannot terminate a DO loop"},
    {{"LOGICAL L", "DO 10 I = 1, 10", "   10 IF (L) THEN", "END IF"},
     "line 3: block IF statement cannot terminate a DO loop"},
    {{"LOGICAL L", "DO 10 I = 1, 10", "IF (L) THEN", "   10 ELSE",
      "END IF"},
     "line 4: ELSE statement cannot terminate a DO loop"},
    {{"LOGICAL L", "DO 10 I = 1, 10", "IF (L) THEN", "   10 END IF"},
     "line 4: END IF statement cannot terminate a DO loop"},
    // ordering rejects it first (gfortran too)
    {{"DO 10 I = 1, 10", "   10 INTEGER K"},
     "line 2: type statement cannot follow executable statements"},
  });
  EXPECT_EQ(error_of(source({"DO 10 I = 1, 10", "   10 END"})),
            "line 2: END statement cannot terminate a DO loop");
}

TEST_F(ParserControlTest, DoNestingErrors) {
  expect_errors({
    {{"DO 20 I = 1, 10", "DO 10 J = 1, 10", "   20 CONTINUE",
      "   10 CONTINUE"},
     "line 3: statement 20 ends a DO loop but the DO loop at line 2 is not "
     "closed (constructs must nest)"},
    {{"LOGICAL L", "DO 10 I = 1, 10", "IF (L) THEN", "   10 CONTINUE",
      "END IF"},
     "line 4: statement 10 ends a DO loop but the IF block at line 3 is not "
     "closed (constructs must nest)"},
    {{"LOGICAL L", "IF (L) THEN", "DO 10 I = 1, 10", "END IF",
      "   10 CONTINUE"},
     "line 4: END IF inside the DO loop at line 3"},
    {{"LOGICAL L", "IF (L) THEN", "DO 10 I = 1, 10", "ELSE",
      "   10 CONTINUE", "END IF"},
     "line 4: ELSE inside the DO loop at line 3"},
    {{"LOGICAL L", "DO I = 1, 2", "IF (L) THEN", "END DO", "END IF"},
     "line 4: END DO inside the IF block at line 3"},
    {{"DO 10 I = 1, 10", "END DO", "   10 CONTINUE"},
     "line 2: END DO of the DO loop at line 1 must be labelled 10"},
    {{"DO 10 I = 1, 10", "   20 END DO", "   10 CONTINUE"},
     "line 2: END DO of the DO loop at line 1 must be labelled 10"},
    {{"DO 10 I = 1, 10", "DO J = 1, 2", "   10 END DO"},
     "line 3: END DO 10 closes an inner DO loop but is the terminal of an "
     "enclosing one"},
    {{"END DO"}, "line 1: END DO without a matching DO"},
    {{"DO 10 I = 1, 10", "X = 1"},
     "line 3: the DO loop at line 1 is not closed before END (missing "
     "statement 10)"},
    {{"DO I = 1, 10"},
     "line 2: the DO loop at line 1 is not closed before END (missing END "
     "DO)"},
    {{"LOGICAL L", "DO WHILE (L)"},
     "line 3: the DO WHILE loop at line 2 is not closed before END (missing "
     "END DO)"},
    {{"   10 CONTINUE", "DO 10 I = 1, 10"},
     "line 3: the DO loop at line 2 is not closed before END (missing "
     "statement 10)"},
    {{"   10 DO 10 I = 1, 10"},
     "line 1: DO statement cannot be its own terminal statement"},
    {{"DO 0 I = 1, 2"}, "line 1: invalid statement label '0'"},
    {{"DO 100000 I = 1, 2"}, "line 1: invalid statement label '100000'"},
    {{"DO I = 1, 2", "END DO X"}, "line 2: unexpected 'X'"},
  });
}

TEST_F(ParserControlTest, DoVariableRules) {
  // REAL and DOUBLE PRECISION variables are a deleted feature gfortran
  // -std=legacy accepts; so are a dummy, a COMMON variable, the function
  // result and an intrinsic's name
  EXPECT_EQ(error_of(source({
    "FUNCTION F(N)", "COMMON /C/ K", "DOUBLE PRECISION D", "INTEGER*2 I2",
    "REAL*16 Q", "DO 10 D = 1, 2", "DO 10 I2 = 1, 2", "DO 10 Q = 1, 2",
    "DO 10 N = 1, 2", "DO 10 K = 1, 2", "DO 10 F = 1, 2",
    "DO 10 SIN = 1, 2", "   10 CONTINUE", "END",
  })), "");
  expect_errors({
    {{"COMPLEX C", "DO 10 C = 1, 2", "   10 CONTINUE"},
     "line 2: DO variable 'C' must be INTEGER, REAL or DOUBLE PRECISION, "
     "not COMPLEX"},
    {{"LOGICAL L", "DO 10 L = 1, 2", "   10 CONTINUE"},
     "line 2: DO variable 'L' must be INTEGER, REAL or DOUBLE PRECISION, "
     "not LOGICAL"},
    {{"DIMENSION A(3)", "DO 10 A(1) = 1, 2", "   10 CONTINUE"},
     "line 2: DO variable 'A' must be a scalar variable"},
    {{"DIMENSION J(3)", "DO 10 J = 1, 2", "   10 CONTINUE"},
     "line 2: DO variable 'J' must be a scalar variable"},
    {{"PARAMETER (N = 1)", "DO 10 N = 1, 2", "   10 CONTINUE"},
     "line 2: 'N' is not a variable"},
    {{"EXTERNAL F", "DO 10 F = 1, 2", "   10 CONTINUE"},
     "line 2: 'F' is not a variable"},
    {{"INTRINSIC SIN", "DO 10 SIN = 1, 2", "   10 CONTINUE"},
     "line 2: 'SIN' is not a variable"},
    {{"F(X) = X", "DO 10 F = 1, 2", "   10 CONTINUE"},
     "line 2: 'F' is not a variable"},
    {{"DO 10 I = 1, 2, 3, 4", "   10 CONTINUE"}, "line 1: unexpected ','"},
    {{"DO 10 I = (1.0, 2.0), 2", "   10 CONTINUE"},
     "line 1: initial value of a DO loop must be INTEGER, REAL or DOUBLE "
     "PRECISION, not COMPLEX"},
    {{"DO 10 I = 1, .TRUE.", "   10 CONTINUE"},
     "line 1: limit of a DO loop must be INTEGER, REAL or DOUBLE "
     "PRECISION, not LOGICAL"},
    {{"DO 10 I = 1, 2, 'A'", "   10 CONTINUE"},
     "line 1: step of a DO loop must be INTEGER, REAL or DOUBLE PRECISION, "
     "not CHARACTER*1"},
  });
}

// gfortran: Variable 'i' cannot be redefined inside loop beginning at (1)
TEST_F(ParserControlTest, ActiveDoVariableIsProtected) {
  EXPECT_EQ(error_of(source({
    "CHARACTER*4 C", "DIMENSION J(3)", "DO 10 I = 1, 2", "J(I) = I",
    "C(I:I) = 'A'", "CALL S(I)", "ASSIGN 10 TO I", "   10 CONTINUE",
    "I = 5", "DO 20 I = 1, 2", "DO 20 K = 1, 2", "   20 CONTINUE", "I = 1",
    "K = 1", "END",
  })), "");
  expect_errors({
    {{"DO 10 I = 1, 10", "I = 5", "   10 CONTINUE"},
     "line 2: DO variable 'I' cannot be assigned inside its loop"},
    {{"LOGICAL L", "DO 10 I = 1, 10", "IF (L) I = 5", "   10 CONTINUE"},
     "line 3: DO variable 'I' cannot be assigned inside its loop"},
    {{"DO 10 I = 1, 10", "   10 I = 5"},
     "line 2: DO variable 'I' cannot be assigned inside its loop"},
    {{"DO 10 i = 1, 10", "I = 5", "   10 CONTINUE"},
     "line 2: DO variable 'I' cannot be assigned inside its loop"},
    {{"LOGICAL L", "DO I = 1, 10", "DO WHILE (L)", "I = 2", "END DO",
      "END DO"},
     "line 4: DO variable 'I' cannot be assigned inside its loop"},
    {{"DO 10 I = 1, 10", "DO 20 I = 1, 10", "   20 CONTINUE",
      "   10 CONTINUE"},
     "line 2: DO variable 'I' is already the variable of an enclosing DO "
     "loop"},
    {{"DO 10 I = 1, 10", "DO 10 I = 1, 10", "   10 CONTINUE"},
     "line 2: DO variable 'I' is already the variable of an enclosing DO "
     "loop"},
  });
}

TEST_F(ParserControlTest, DoStepCannotBeConstantZero) {
  EXPECT_EQ(error_of(source({"DO 10 I = 1, 10, N", "   10 CONTINUE",
                             "END"})), "");
  expect_errors({
    {{"DO 10 I = 1, 10, 0", "   10 CONTINUE"},
     "line 1: step of a DO loop cannot be zero"},
    {{"DO 10 I = 1, 10, -0", "   10 CONTINUE"},
     "line 1: step of a DO loop cannot be zero"},
    {{"PARAMETER (N = 0)", "DO 10 I = 1, 10, N", "   10 CONTINUE"},
     "line 2: step of a DO loop cannot be zero"},
    {{"DO 10 X = 1.0, 2.0, 0.5 - 0.5", "   10 CONTINUE"},
     "line 1: step of a DO loop cannot be zero"},
    {{"DO 10 X = 1, 10, 0D0", "   10 CONTINUE"},
     "line 1: step of a DO loop cannot be zero"},
    {{"DO 10 I = 1, 10, MOD(4, 2)", "   10 CONTINUE"},
     "line 1: step of a DO loop cannot be zero"},
  });
}

TEST_F(ParserControlTest, DoWhileErrors) {
  expect_errors({
    {{"DO WHILE (I)", "END DO"},
     "line 1: DO WHILE condition must be LOGICAL, not INTEGER"},
    {{"LOGICAL L", "DO WHILE L", "END DO"},
     "line 2: expected '(', found 'L'"},
    {{"LOGICAL L", "DO WHILE (L) X", "END DO"}, "line 2: unexpected 'X'"},
    {{"LOGICAL L", "DO 0 WHILE (L)", "END DO"},
     "line 2: invalid statement label '0'"},
  });
  // keyword-named DO variables
  EXPECT_EQ(error_of(source({"DO 10 DO = 1, 2", "DO 10 WHILE = 1, 2",
                             "   10 CONTINUE", "END"})), "");
}

// ============================================================
// STOP, PAUSE, CONTINUE
// ============================================================

// gfortran -std=legacy takes any INTEGER or CHARACTER expression as the
// code, beyond F77's 5 digits.
TEST_F(ParserControlTest, StopAndPauseCodes) {
  const CmpStmt& b = parsed_body({
    "CHARACTER*4 C", "INTEGER*8 K", "STOP", "STOP 12345", "STOP 123456",
    "STOP 'done'", "STOP K", "STOP -1", "STOP 'A' // C", "PAUSE",
    "PAUSE 1 + 2", "PAUSE C", "END",
  });
  EXPECT_EQ(as<Stop>(b.stmts[2])->message, nullptr);
  EXPECT_EQ(sexpr(as<Stop>(b.stmts[4])->message), "123456");
  EXPECT_EQ(sexpr(as<Stop>(b.stmts[7])->message), "(neg 1)");
  EXPECT_EQ(as<Pause>(b.stmts[9])->message, nullptr);
  EXPECT_EQ(sexpr(as<Pause>(b.stmts[10])->message), "(+ 1 2)");
  expect_errors({
    {{"STOP 1.0"}, "line 1: STOP code must be INTEGER or CHARACTER"},
    {{"STOP .TRUE."}, "line 1: STOP code must be INTEGER or CHARACTER"},
    // the Hollerith STOP code is rejected as by gfortran (before
    // lexer-blank-followups STOP4 was read as a name: unexpected 'HABCD')
    {{"STOP 4HABCD"}, "line 1: STOP code must be INTEGER or CHARACTER"},
    {{"STOP 4 HAB C"}, "line 1: STOP code must be INTEGER or CHARACTER"},
    {{"STOP4HABCD"}, "line 1: STOP code must be INTEGER or CHARACTER"},
    {{"PAUSE 2HAB"}, "line 1: PAUSE code must be INTEGER or CHARACTER"},
    {{"IF (.TRUE.) STOP 4HABCD"},
     "line 1: STOP code must be INTEGER or CHARACTER"},
    {{"PAUSE 1.0"}, "line 1: PAUSE code must be INTEGER or CHARACTER"},
    {{"CONTINUE 1"}, "line 1: unexpected '1'"},
  });
}

// parser-type-followups, gfortran -std=legacy messages: a Hollerith code
// with more after it is "Syntax error in STOP statement", a quote among
// its characters is part of it ("STOP code at (1) must be either INTEGER
// or CHARACTER type"; before: unterminated character constant).
TEST_F(ParserControlTest, MalformedHollerithStopCodes) {
  expect_errors({
    {{"STOP 2HABCD"}, "line 1: syntax error in STOP statement"},
    {{"STOP 1HA, 2"}, "line 1: syntax error in STOP statement"},
    {{"PAUSE 2HABCD"}, "line 1: syntax error in PAUSE statement"},
    {{"STOP 2HA'"}, "line 1: STOP code must be INTEGER or CHARACTER"},
    {{"STOP 3H'AB"}, "line 1: STOP code must be INTEGER or CHARACTER"},
    {{"PAUSE 2HA'"}, "line 1: PAUSE code must be INTEGER or CHARACTER"},
    {{"STOP 2HAB"}, "line 1: STOP code must be INTEGER or CHARACTER"},
    {{"STOP (2HAB)"}, "line 1: STOP code must be INTEGER or CHARACTER"},
    // the Hollerith characters are counted as written, blanks included
    {{"STOP 2HA 'X'"}, "line 1: syntax error in STOP statement"},
    {{"STOP 2HA 'X"}, "line 1: syntax error in STOP statement"},
    {{"STOP 4HA'B'"}, "line 1: STOP code must be INTEGER or CHARACTER"},
    {{"STOP 3HA='"}, "line 1: STOP code must be INTEGER or CHARACTER"},
    // more after the Hollerith characters that took the quote
    {{"STOP 2HA'B'"}, "line 1: syntax error in STOP statement"},
    {{"PAUSE 1H'X"}, "line 1: syntax error in PAUSE statement"},
    {{"STOP 3HA'B "}, "line 1: STOP code must be INTEGER or CHARACTER"},
  });
  // an H ending a line takes its pad blanks: the quote comes after them
  EXPECT_EQ(error_of(source({"STOP 2H"}) + "     $A'\n" + source({"END"})),
            "line 2: syntax error in STOP statement");
  // names that start like a Hollerith STOP code
  EXPECT_EQ(error_of(source({"CHARACTER*1 STOP2H, STOP9H(2)",
                             "STOP2H = 'X'", "STOP9H(1) = 'Y'", "END"})),
            "");
  // a quote before the '=' of an assignment (gfortran accepts these)
  EXPECT_EQ(error_of(source({
                "CHARACTER*4 STOP2HA(100), STOP2HB", "INTEGER PAUSE1HA(5)",
                "STOP2HA(ICHAR('A')) = 'X'", "PAUSE1HA(INDEX('AB','B')) = 1",
                "STOP2HB(1:LEN('AB')) = 'X'", "STOP2HA(ICHAR("}) +
                "     $'A')) = 'Y'\n" + source({"END"})),
            "");
  std::string tabs = "\tCHARACTER*4 STOP3H(100)\n\tSTOP3H(ICHAR(\n"
                     "\t1'A')) = 'X'\n\tEND\n";
  EXPECT_EQ(error_of(tabs), "");
}

// ============================================================
// Alternate returns
// ============================================================

TEST_F(ParserControlTest, AlternateReturns) {
  mTree = parse(source({
    "SUBROUTINE S(A, *, *)", "INTEGER*2 K", "CALL T(*10, A, * 20, *010)",
    "RETURN", "RETURN 1", "RETURN K + 1", "   10 CONTINUE",
    "   20 CONTINUE", "END", "SUBROUTINE U", "RETURN 1", "END",
  }));
  const auto* sub = as<Sub>(mTree->units.at(0));
  ASSERT_EQ(sub->parameters.size(), 3u);
  EXPECT_EQ(sub->parameters[1], "*");
  EXPECT_FALSE(sub->symbols.find("*").has_value());
  const CmpStmt& b = body(*mTree);
  const Call* call = as<Call>(b.stmts[1]);
  ASSERT_EQ(call->arguments.size(), 4u);
  EXPECT_EQ(as<AltReturn>(call->arguments[0])->target, 10);
  EXPECT_EQ(as<AltReturn>(call->arguments[2])->target, 20);
  EXPECT_EQ(as<AltReturn>(call->arguments[3])->target, 10);
  EXPECT_EQ(as<Return>(b.stmts[2])->expr, nullptr);
  EXPECT_EQ(sexpr(as<Return>(b.stmts[4])->expr), "(+ K 1)");
  // gfortran accepts a plain RETURN in a main program
  EXPECT_EQ(error_of(source({"RETURN", "END"})), "");
  EXPECT_EQ(error_of(source({"PROGRAM P", "RETURN", "END"})), "");
}

TEST_F(ParserControlTest, AlternateReturnErrors) {
  expect_errors({
    {{"FUNCTION F(*)"},
     "line 1: alternate return dummy argument '*' is allowed only in a "
     "SUBROUTINE or its ENTRY"},
    {{"F(*) = 1", "X = 1"},
     "line 1: alternate return dummy argument '*' is allowed only in a "
     "SUBROUTINE or its ENTRY"},
    {{"X = F(*10)", "   10 CONTINUE"},
     "line 1: alternate return argument '*' is allowed only in a CALL "
     "statement"},
    {{"CALL S(*J)"}, "line 1: expected a statement label, found 'J'"},
    {{"CALL S(*)"}, "line 1: expected a statement label, found ')'"},
    {{"CALL S(*0)"}, "line 1: invalid statement label '0'"},
    {{"CALL S(&10)", "   10 CONTINUE"}, "line 1: unexpected '&'"},
    {{"FUNCTION F(X)", "RETURN 1"},
     "line 2: alternate RETURN is allowed only in a SUBROUTINE"},
    {{"RETURN 1"},
     "line 1: alternate RETURN is allowed only in a SUBROUTINE"},
    {{"SUBROUTINE S(X, *)", "RETURN X"},
     "line 2: alternate RETURN index must be INTEGER, not REAL"},
    {{"SUBROUTINE S(*)", "RETURN 'A'"},
     "line 2: alternate RETURN index must be INTEGER, not CHARACTER*1"},
    {{"SUBROUTINE S(A, , B)"},
     "line 1: expected dummy argument name, found ','"},
  });
}

// ============================================================
// ENTRY
// ============================================================

TEST_F(ParserControlTest, EntryStatements) {
  mTree = parse(source({
    "SUBROUTINE S(A)", "   10 ENTRY E(B, *, N)", "DIMENSION B(N)", "X = A",
    "Y = B(1)", "ENTRY E2", "ENTRY E3()", "END",
    "REAL FUNCTION F(X)", "INTEGER G", "DOUBLE PRECISION H", "F = X",
    "ENTRY G(X)", "G = 1", "ENTRY H(Y)", "H = Y", "ENTRY IK", "IK = 2",
    "END",
    // E4, not E: two ENTRY E of one file share a global name (gfortran)
    "CHARACTER*4 FUNCTION C(X)", "CHARACTER*5 D", "CHARACTER*(*) E4",
    "C = 'A'", "ENTRY D(X)", "ENTRY E4(X)", "END",
  }));
  const auto* sub = as<Sub>(mTree->units.at(0));
  const Entry* e = as<Entry>(sub->body.stmts.at(0));
  EXPECT_EQ(e->name, "E");
  EXPECT_EQ(e->label, 10);
  ASSERT_EQ(e->parameters.size(), 3u);
  EXPECT_EQ(e->parameters[1], "*");
  EXPECT_EQ(e->rtype.type, TY::VOID);
  EXPECT_TRUE(sub->symbols.find("B")->get().dummy);
  EXPECT_TRUE(sub->symbols.find("N")->get().dummy);
  // a SUBROUTINE entry name is a procedure name
  EXPECT_TRUE(sub->symbols.find("E2")->get().external);
  const auto* fun = as<Function>(mTree->units.at(1));
  std::vector<const Entry*> entries;
  for (const ASTNode* node : fun->body.stmts)
    if (auto* entry = dynamic_cast<const Entry*>(node))
      entries.push_back(entry);
  ASSERT_EQ(entries.size(), 3u);
  EXPECT_EQ(entries[0]->rtype.type, TY::INTEGER);
  EXPECT_EQ(entries[1]->rtype.type, TY::DOUBLE);
  EXPECT_EQ(entries[2]->rtype.type, TY::INTEGER);
  const auto* chr = as<Function>(mTree->units.at(2));
  EXPECT_EQ(as<Entry>(chr->body.stmts.at(3))->rtype.size, 5u);
  EXPECT_TRUE(as<Entry>(chr->body.stmts.at(4))->rtype.varlen);
}

// gfortran -std=legacy: "Variable 'b' is used at (1) before the ENTRY
// statement in which it is a parameter"; statement function bodies,
// procedures and dummies of the header or an earlier ENTRY are not.
TEST_F(ParserControlTest, EntryDummyUsedBeforeItsEntry) {
  expect_errors({
    {{"SUBROUTINE S(A)", "X = B", "RETURN", "ENTRY E(B)"},
     "line 4: variable 'B' is used before the ENTRY "
     "statement in which it is a dummy argument"},
    {{"SUBROUTINE S(A)", "B = 1.0", "RETURN", "ENTRY E(B)"},
     "line 4: variable 'B' is used before the ENTRY "
     "statement in which it is a dummy argument"},
    {{"SUBROUTINE S(A)", "DIMENSION B(3)", "X = B(1)", "RETURN",
      "ENTRY E(B)"}, "line 5: variable 'B' is used before the ENTRY "
     "statement in which it is a dummy argument"},
    {{"SUBROUTINE S(A)", "CHARACTER*(*) B", "PRINT *, LEN(B)", "RETURN",
      "ENTRY E(B)"}, "line 5: variable 'B' is used before the ENTRY "
     "statement in which it is a dummy argument"},
    {{"SUBROUTINE S(A)", "READ *, B", "RETURN", "ENTRY E(B)"},
     "line 4: variable 'B' is used before the ENTRY "
     "statement in which it is a dummy argument"},
    {{"SUBROUTINE S(A)", "IF (B .GT. 0) X = 1", "RETURN", "ENTRY E(B)"},
     "line 4: variable 'B' is used before the ENTRY "
     "statement in which it is a dummy argument"},
    {{"SUBROUTINE S(A)", "DO 10 B = 1, 2", "   10 CONTINUE", "RETURN",
      "ENTRY E(B)"}, "line 5: variable 'B' is used before the ENTRY "
     "statement in which it is a dummy argument"},
    {{"SUBROUTINE S(A)", "CALL T(B)", "RETURN", "ENTRY E(B)"},
     "line 4: variable 'B' is used before the ENTRY "
     "statement in which it is a dummy argument"},
    {{"FUNCTION F(A)", "F = ABS(B)", "RETURN", "ENTRY E(B)"},
     "line 4: variable 'B' is used before the ENTRY "
     "statement in which it is a dummy argument"},
    {{"SUBROUTINE S(A)", "REAL B", "X = A", "RETURN", "ENTRY E(B)",
      "X = B"}, ""},
    {{"SUBROUTINE S(A)", "X = A", "RETURN", "ENTRY E(A, B)", "X = B"}, ""},
    {{"SUBROUTINE S(A)", "X(Y) = Y + B", "RETURN", "ENTRY E(B)"}, ""},
    {{"SUBROUTINE S(A)", "CALL B", "RETURN", "ENTRY E(B)"}, ""},
    {{"FUNCTION F(A)", "F = G(1.0)", "RETURN", "ENTRY E(G)"}, ""},
    {{"SUBROUTINE S(A)", "X = 1", "ENTRY E(B)", "X = B", "ENTRY E2(C)",
      "Y = C + B"}, ""},
    // an adjustable bound in the specification part is no use
    {{"SUBROUTINE S(A)", "DIMENSION Z(N)", "RETURN", "ENTRY E(Z, N)"}, ""},
  });
}

TEST_F(ParserControlTest, EntryErrors) {
  expect_errors({
    {{"ENTRY E"}, "line 1: ENTRY statement in a main program"},
    {{"PROGRAM P", "ENTRY E"}, "line 2: ENTRY statement in a main program"},
    {{"BLOCK DATA B", "ENTRY E"},
     "line 2: ENTRY statement in a BLOCK DATA unit"},
    {{"SUBROUTINE S", "DO 10 I = 1, 2", "ENTRY E", "   10 CONTINUE"},
     "line 3: ENTRY statement inside the DO loop at line 2"},
    {{"SUBROUTINE S(L)", "LOGICAL L", "IF (L) THEN", "ENTRY E", "END IF"},
     "line 4: ENTRY statement inside the IF block at line 3"},
    {{"SUBROUTINE S", "ENTRY S"},
     "line 2: ENTRY name 'S' is the name of the unit"},
    {{"FUNCTION F(X)", "ENTRY F(X)"},
     "line 2: ENTRY name 'F' is the name of the unit"},
    {{"SUBROUTINE S", "ENTRY E", "ENTRY E"}, "line 3: duplicate ENTRY 'E'"},
    {{"SUBROUTINE S", "ENTRY E(A, A)"},
     "line 2: duplicate dummy argument 'A'"},
    {{"FUNCTION F(X)", "ENTRY G(*)"},
     "line 2: alternate return dummy argument '*' is allowed only in a "
     "SUBROUTINE or its ENTRY"},
    {{"SUBROUTINE S(A)", "ENTRY A"},
     "line 2: ENTRY name 'A' cannot be a dummy argument"},
    {{"SUBROUTINE S(A)", "ENTRY E(B)", "ENTRY B"},
     "line 3: ENTRY name 'B' cannot be a dummy argument"},
    {{"SUBROUTINE S", "ENTRY E(E)"},
     "line 2: 'E' cannot be a dummy argument of ENTRY 'E'"},
    {{"SUBROUTINE S", "PARAMETER (E = 1)", "ENTRY E"},
     "line 3: ENTRY name 'E' cannot be a PARAMETER"},
    {{"SUBROUTINE S", "DIMENSION E(2)", "ENTRY E"},
     "line 3: ENTRY name 'E' cannot be an array"},
    {{"FUNCTION F(X)", "ENTRY G(X)", "DIMENSION G(2)"},
     "line 2: ENTRY name 'G' cannot be an array"},
    {{"SUBROUTINE S", "COMMON /C/ E", "ENTRY E"},
     "line 3: ENTRY name 'E' cannot be in COMMON"},
    {{"SUBROUTINE S", "E(X) = X", "ENTRY E"},
     "line 3: ENTRY name 'E' cannot be a statement function"},
    {{"FUNCTION F(X)", "SAVE G", "ENTRY G(X)"},
     "line 3: ENTRY name 'G' cannot be saved"},
    {{"SUBROUTINE S", "EXTERNAL E", "ENTRY E"},
     "line 3: ENTRY name 'E' is declared EXTERNAL"},
    {{"FUNCTION F(X)", "ENTRY G(X)", "EXTERNAL G"},
     "line 2: ENTRY name 'G' cannot be a procedure"},
    // a SUBROUTINE entry name is not a variable
    {{"SUBROUTINE S", "ENTRY E", "E = 1.0"},
     "line 3: 'E' is a procedure, not a variable"},
    {{"SUBROUTINE S", "ENTRY E", "X = E"},
     "line 3: procedure 'E' requires an argument list"},
    {{"SUBROUTINE S", "ENTRY E", "EXTERNAL E"},
     "line 3: duplicate EXTERNAL 'E'"},
    {{"SUBROUTINE S", "ENTRY"},
     "line 2: expected entry name, found end of statement"},
  });
}

// gfortran: equal result types, CHARACTER with CHARACTER (any lengths), or
// default INTEGER, REAL, DOUBLE PRECISION, COMPLEX and LOGICAL.
TEST_F(ParserControlTest, EntryResultTypes) {
  const char* ok[] = {
    "LOGICAL G", "COMPLEX G", "DOUBLE PRECISION G", "INTEGER G",
  };
  for (const char* decl : ok)
    EXPECT_EQ(error_of(source({"FUNCTION F(X)", decl, "F = 1",
                               "ENTRY G(X)", "END"})), "") << decl;
  EXPECT_EQ(error_of(source({"INTEGER*2 FUNCTION F(X)", "INTEGER*2 G",
                             "ENTRY G(X)", "END"})), "");
  expect_errors({
    {{"FUNCTION F(X)", "INTEGER*2 G", "ENTRY G(X)"},
     "line 3: ENTRY 'G' of type INTEGER*2 cannot share the result of "
     "FUNCTION 'F' of type REAL (gfortran allows only equal types, "
     "CHARACTER with CHARACTER, or default INTEGER, REAL, DOUBLE "
     "PRECISION, COMPLEX and LOGICAL)"},
    {{"FUNCTION F(X)", "COMPLEX*16 G", "ENTRY G(X)"},
     "line 3: ENTRY 'G' of type COMPLEX*16 cannot share the result of "
     "FUNCTION 'F' of type REAL (gfortran allows only equal types, "
     "CHARACTER with CHARACTER, or default INTEGER, REAL, DOUBLE "
     "PRECISION, COMPLEX and LOGICAL)"},
    {{"INTEGER*2 FUNCTION F(X)", "ENTRY IG(X)"},
     "line 2: ENTRY 'IG' of type INTEGER cannot share the result of "
     "FUNCTION 'F' of type INTEGER*2 (gfortran allows only equal types, "
     "CHARACTER with CHARACTER, or default INTEGER, REAL, DOUBLE "
     "PRECISION, COMPLEX and LOGICAL)"},
    {{"CHARACTER*4 FUNCTION F(X)", "ENTRY G(X)"},
     "line 2: ENTRY 'G' of type REAL cannot share the result of FUNCTION "
     "'F' of type CHARACTER*4 (gfortran allows only equal types, CHARACTER "
     "with CHARACTER, or default INTEGER, REAL, DOUBLE PRECISION, COMPLEX "
     "and LOGICAL)"},
  });
}

// ============================================================
// Speed and printing
// ============================================================

// Constructs are kept on a stack with hashed DO variables and terminal
// labels, so each statement costs O(1) whatever the nesting depth.
TEST_F(ParserControlTest, PathologicalNestingParsesFast) {
  // n labelled DO loops nested, with 10 n statements inside
  expect_linear_parse([](int n) {
    std::string text;
    for (int i = 0; i < n; ++i)
      text += "      DO " + std::to_string(10000 + i) + " I" +
              std::to_string(i) + " = 1, 2\n";
    for (int i = 0; i < 10 * n; ++i)
      text += "      X = I0 + 1\n";
    for (int i = n; i-- > 0;)
      text += std::to_string(10000 + i) + " CONTINUE\n";
    return text + "      END\n";
  }, 500);
  // n nested DO loops sharing one terminal statement
  expect_linear_parse([](int n) {
    std::string text;
    for (int i = 0; i < n; ++i)
      text += "      DO 10 I" + std::to_string(i) + " = 1, 2\n";
    return text + "   10 CONTINUE\n      END\n";
  }, 2000);
  // IF blocks and DO WHILE loops alternating, 2 n deep
  expect_linear_parse([](int n) {
    std::string text = "      LOGICAL L\n";
    for (int i = 0; i < n; ++i)
      text += "      IF (L) THEN\n      DO WHILE (L)\n";
    for (int i = 0; i < n; ++i)
      text += "      END DO\n      END IF\n";
    return text + "      END\n";
  }, 500);
  // an IF block with n ELSE IF branches
  expect_linear_parse([](int n) {
    std::string text = "      LOGICAL L\n      IF (L) THEN\n";
    for (int i = 0; i < n; ++i)
      text += "      X = 1\n      ELSE IF (L) THEN\n";
    return text + "      END IF\n      END\n";
  }, 5000);
  EXPECT_EQ(as<If>(body(*mTree).stmts.at(1))->conditions.size(), 20001u);
}

TEST_F(ParserControlTest, DebugPrinterShowsControlNodes) {
  mTree = parse(source({
    "SUBROUTINE S(L, *)", "LOGICAL L", "IF (L) THEN", "ELSE IF (L) THEN",
    "   20 ELSE", "END IF", "DO 10 I = 1, 2, 1", "   10 CONTINUE",
    "DO WHILE (L)", "END DO", "GOTO (30, 40) I", "IF (I) 30, 40, 40",
    "ASSIGN 30 TO J", "GOTO J", "CALL T(*40)", "   30 CONTINUE",
    "   40 RETURN 1", "END",
    "FUNCTION F(X)", "ENTRY G(X)", "END",
  }));
  std::string text = printed();
  for (const char* expected : {
         "        elseif:\n          condition:\n",
         "    else { label=20 }:\n",
         "Do { terminal=10 }\n        variable:\n",
         "        step:\n",
         "DoWhile\n        condition:\n",
         "ComputedGoto { labels=[30, 40] }\n        index:\n",
         "ArithIf { labels=[30, 40, 40] }\n        expr:\n",
         "AssignLabel { target=30 }\n        variable:\n",
         "Goto { labels=[] }\n        var:\n",
         "AltReturn { target=40 }\n",
         "Sub { name=\"S\", params=[L, *] }",
         "Entry { name=\"G\", rtype=REAL, params=[X] }",
       })
    EXPECT_NE(text.find(expected), std::string::npos) << expected << text;
}

} // namespace f77i
