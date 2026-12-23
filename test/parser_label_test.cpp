#include <chrono>
#include <initializer_list>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ast.h>
#include <parser.h>

#include <parser_fixture.h>

// Statement label checks (parser slice E, ADR-034). Expected acceptance and
// rejection come from gfortran -std=legacy -fsyntax-only, except jumps into
// DO loops and IF blocks, which gfortran -std=legacy accepts and the parser
// rejects (gfortran -std=f95: "Label at (1) is not in the same block").

namespace f77i {

using parser_test::source;

namespace {

struct ErrorCase {
  std::initializer_list<std::string> lines;
  const char* error;
};

} // namespace

struct ParserLabelTest : ParserTest {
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

  double parse_seconds(const std::string& text) {
    auto start = std::chrono::steady_clock::now();
    mTree = parse(text);
    std::chrono::duration<double> elapsed =
        std::chrono::steady_clock::now() - start;
    return elapsed.count();
  }
};

// ============================================================
// Definitions and references
// ============================================================

TEST_F(ParserLabelTest, DuplicateLabels) {
  expect_errors({
    {{"   10 CONTINUE", "   10 CONTINUE"},
     "line 2: duplicate statement label 10 (first at line 1)"},
    {{"   10 FORMAT (I5)", "   10 CONTINUE"},
     "line 2: duplicate statement label 10 (first at line 1)"},
    {{"LOGICAL L", "IF (L) THEN", "   10 END IF", "   10 CONTINUE"},
     "line 4: duplicate statement label 10 (first at line 3)"},
    {{"DO 10 I = 1, 2", "   10 CONTINUE", "DO 10 J = 1, 2", "   10 CONTINUE"},
     "line 4: duplicate statement label 10 (first at line 2)"},
    // a unit header's label belongs to the unit
    {{"   10 SUBROUTINE S", "   10 CONTINUE"},
     "line 2: duplicate statement label 10 (first at line 1)"},
  });
  // labels are local to their unit
  EXPECT_EQ(error_of(source({"   10 CONTINUE", "END", "SUBROUTINE S",
                             "   10 CONTINUE", "END"})), "");
}

TEST_F(ParserLabelTest, UndefinedLabels) {
  expect_errors({
    {{"GO TO 20"}, "line 1: label 20 is never defined"},
    {{"GO TO (10, 20), I", "   10 CONTINUE"},
     "line 1: label 20 is never defined"},
    {{"GO TO (10, 20, 30), I", "   10 CONTINUE", "   20 CONTINUE"},
     "line 1: label 30 is never defined"},
    {{"IF (X) 10, 20, 10", "   10 CONTINUE"},
     "line 1: label 20 is never defined"},
    {{"ASSIGN 30 TO I", "GO TO I"}, "line 1: ASSIGN label 30 is never defined"},
    {{"ASSIGN 10 TO I", "GO TO I, (10, 40)", "   10 CONTINUE"},
     "line 2: label 40 is never defined"},
    {{"WRITE (6, 100) X"}, "line 1: FORMAT label 100 is never defined"},
    {{"READ (5, *, ERR=50) X"}, "line 1: ERR= label 50 is never defined"},
    {{"READ (5, *, END=50) X"}, "line 1: END= label 50 is never defined"},
    {{"CALL S(*50)"}, "line 1: label 50 is never defined"},
    {{"OPEN (10, FILE='x', ERR=10)"},
     "line 1: ERR= label 10 is never defined"},
    // labels of another unit do not count
    {{"GO TO 10", "END", "SUBROUTINE S", "   10 CONTINUE"},
     "line 1: label 10 is never defined"},
  });
}

TEST_F(ParserLabelTest, LabelKinds) {
  expect_errors({
    // gfortran: "Label 100 at (1) already referenced as branch target"
    {{"GO TO 100", "  100 FORMAT (I5)"},
     "line 1: label 100 names a FORMAT statement at line 2, which is not a "
     "branch target"},
    {{"READ (5, *, ERR=100) X", "  100 FORMAT (I5)"},
     "line 1: ERR= label 100 names a FORMAT statement at line 2, which is "
     "not a branch target"},
    {{"CALL S(*10)", "   10 FORMAT (I5)"},
     "line 1: label 10 names a FORMAT statement at line 2, which is not a "
     "branch target"},
    {{"ASSIGN 10 TO I", "GO TO I, (10)", "   10 FORMAT (I5)"},
     "line 2: label 10 names a FORMAT statement at line 3, which is not a "
     "branch target"},
    // gfortran: "Label 10 at (1) already referenced as a format label"
    {{"WRITE (6, 10) X", "   10 CONTINUE"},
     "line 1: FORMAT label 10 names an executable statement at line 2, not "
     "a FORMAT statement"},
    {{"WRITE (6, 10)", "   10 END"},
     "line 1: FORMAT label 10 names an executable statement at line 2, not "
     "a FORMAT statement"},
    // gfortran: "Statement at (1) is not a valid branch target statement"
    {{"LOGICAL L", "IF (L) THEN", "GO TO 10", "   10 ELSE", "END IF"},
     "line 3: label 10 names an ELSE statement at line 4, which is not a "
     "branch target"},
    {{"LOGICAL L", "IF (L) THEN", "GO TO 10", "   10 ELSE IF (L) THEN",
      "END IF"},
     "line 3: label 10 names an ELSE IF statement at line 4, which is not a "
     "branch target"},
    {{"LOGICAL L", "READ (5, *, END=10) X", "IF (L) THEN", "   10 ELSE",
      "END IF"},
     "line 2: END= label 10 names an ELSE statement at line 4, which is not "
     "a branch target"},
    {{"SUBROUTINE S", "GO TO 10", "   10 ENTRY E"},
     "line 2: label 10 names an ENTRY statement at line 3, which is not a "
     "branch target"},
    {{"   10 INTEGER I", "GO TO 10"},
     "line 2: label 10 names a non-executable statement at line 1, which is "
     "not a branch target"},
    {{"   10 F(X) = X", "GO TO 10"},
     "line 2: label 10 names a non-executable statement at line 1, which is "
     "not a branch target"},
    {{"X = 1", "   10 DATA Y /1.0/", "GO TO 10"},
     "line 3: label 10 names a non-executable statement at line 2, which is "
     "not a branch target"},
    {{"   10 PROGRAM P", "GO TO 10"},
     "line 2: label 10 names a non-executable statement at line 1, which is "
     "not a branch target"},
    {{"LOGICAL L", "IF (L) THEN", "Y = 1", "   10 ELSE", "END IF",
      "WRITE (6, 10)"},
     "line 6: FORMAT label 10 names an ELSE statement at line 4, not a "
     "FORMAT statement"},
    // ASSIGN takes a branch target or a FORMAT (gfortran crashes on others)
    {{"ASSIGN 100 TO I", "WRITE (6, I) X", "  100 FORMAT (I5)"}, ""},
    {{"ASSIGN 100 TO I", "GO TO I", "  100 FORMAT (I5)"}, ""},
    {{"   10 F(X) = X", "ASSIGN 10 TO I"},
     "line 2: ASSIGN label 10 names a non-executable statement at line 1, "
     "which is neither a branch target nor a FORMAT statement"},
    {{"SUBROUTINE S", "ASSIGN 10 TO I", "   10 ENTRY E"},
     "line 2: ASSIGN label 10 names an ENTRY statement at line 3, which is "
     "neither a branch target nor a FORMAT statement"},
    // block IF, DO, labelled END and logical IF statements are targets
    {{"GO TO 10", "   10 IF (X .GT. 0) THEN", "Y = 1", "END IF"}, ""},
    {{"   10 DO 20 I = 1, 3", "   20 CONTINUE", "GO TO 10"}, ""},
    {{"GO TO 10", "   10 IF (X .GT. 0) X = 1"}, ""},
    {{"   10 DO WHILE (X .GT. 0)", "X = X - 1", "IF (X .GT. 5) GO TO 10",
      "END DO"}, ""},
    {{"GO TO 99999", "99999 CONTINUE"}, ""},
  });
  EXPECT_EQ(error_of(source({"GO TO 10", "   10 END"})), "");
}

// ============================================================
// Branches into blocks
// ============================================================

TEST_F(ParserLabelTest, BranchesIntoBlocks) {
  expect_errors({
    {{"GO TO 10", "DO 20 I = 1, 3", "   10 X = 1", "   20 CONTINUE"},
     "line 1: branch to label 10 at line 3 jumps into the DO loop at line 2 "
     "from outside it"},
    {{"GO TO 20", "DO 20 I = 1, 3", "X = 1", "   20 CONTINUE"},
     "line 1: branch to label 20 at line 4 jumps into the DO loop at line 2 "
     "from outside it"},
    {{"DO 30 I = 1, 3", "   10 X = 1", "   30 CONTINUE", "GO TO 10"},
     "line 4: branch to label 10 at line 2 jumps into the DO loop at line 1 "
     "from outside it"},
    {{"GO TO 10", "DO WHILE (X .GT. 0)", "   10 X = 1", "END DO"},
     "line 1: branch to label 10 at line 3 jumps into the DO WHILE loop at "
     "line 2 from outside it"},
    {{"GO TO 10", "DO I = 1, 3", "X = 1", "   10 END DO"},
     "line 1: branch to label 10 at line 4 jumps into the DO loop at line 2 "
     "from outside it"},
    {{"GO TO 10", "IF (X .GT. 0) THEN", "   10 Y = 1", "END IF"},
     "line 1: branch to label 10 at line 3 jumps into the IF block at line 2 "
     "from outside it"},
    {{"IF (X .GT. 0) THEN", "GO TO 10", "ELSE", "   10 Y = 1", "END IF"},
     "line 2: branch to label 10 at line 4 jumps into the ELSE block at line "
     "3 from outside it"},
    {{"IF (X .GT. 0) THEN", "Y = 1", "ELSE IF (X .LT. 0) THEN", "GO TO 10",
      "ELSE IF (X .EQ. 1) THEN", "   10 Y = 2", "END IF"},
     "line 4: branch to label 10 at line 6 jumps into the ELSE IF block at "
     "line 5 from outside it"},
    {{"DO 20 I = 1, 3", "   20 CONTINUE", "READ (5, *, ERR=10) X",
      "DO 30 I = 1, 3", "   10 X = 1", "   30 CONTINUE"},
     "line 3: branch to ERR= label 10 at line 5 jumps into the DO loop at "
     "line 4 from outside it"},
    {{"CALL S(*10)", "DO 30 I = 1, 3", "   10 X = 1", "   30 CONTINUE"},
     "line 1: branch to label 10 at line 3 jumps into the DO loop at line 2 "
     "from outside it"},
    {{"IF (X) 10, 10, 10", "IF (X .GT. 0) THEN", "   10 Y = 1", "END IF"},
     "line 1: branch to label 10 at line 3 jumps into the IF block at line 2 "
     "from outside it"},
    {{"GO TO (10), I", "DO 30 I = 1, 3", "   10 X = 1", "   30 CONTINUE"},
     "line 1: branch to label 10 at line 3 jumps into the DO loop at line 2 "
     "from outside it"},
    {{"ASSIGN 10 TO K", "GO TO K, (10)", "DO 30 I = 1, 3", "   10 X = 1",
      "   30 CONTINUE"},
     "line 2: branch to label 10 at line 4 jumps into the DO loop at line 3 "
     "from outside it"},
    // the outermost entered block is named
    {{"GO TO 10", "IF (X .GT. 0) THEN", "DO 20 I = 1, 2", "   10 Y = 1",
      "   20 CONTINUE", "END IF"},
     "line 1: branch to label 10 at line 4 jumps into the IF block at line 2 "
     "from outside it"},
  });
}

// The FORTRAN 66 "cycle the outer loop" idiom: a branch from the body of
// any DO sharing a terminal to that terminal (gfortran -std=legacy runs the
// terminal statement, then the next iteration of the innermost sharing loop
// that contains the branch, ADR-034).
TEST_F(ParserLabelTest, SharedDoTerminals) {
  expect_errors({
    // resource-style samples from the review (gfortran prints N=5 for the
    // second)
    {{"INTEGER A(3)", "DATA A /1,0,2/", "DO 10 I=1,3",
      "IF (A(I).EQ.0) GO TO 10", "DO 10 J=1,2", "PRINT *, I, J",
      "   10 CONTINUE"}, ""},
    {{"INTEGER A(3), N", "DATA A /1,0,2/", "N = 0", "DO 10 I=1,3",
      "IF (A(I).EQ.0) GO TO 10", "DO 10 J=1,2", "   10 N = N + 1",
      "PRINT *, N"}, ""},
    // three levels, a branch from each
    {{"DIMENSION A(3)", "DO 10 I = 1, 3", "IF (A(I) .EQ. 0) GO TO 10",
      "DO 10 J = 1, 2", "IF (J .EQ. 2) GO TO 10", "DO 10 K = 1, 2",
      "IF (K .EQ. 1) GO TO 10", "   10 N = N + 1"}, ""},
    // from a nested IF block or another loop inside a sharing loop
    {{"DO 10 I = 1, 3", "IF (I .GT. 1) THEN", "GO TO 10", "END IF",
      "DO 10 J = 1, 2", "   10 N = N + 1"}, ""},
    {{"DO 10 I = 1, 3", "DO 20 K = 1, 2", "IF (K .EQ. 2) GO TO 10",
      "   20 CONTINUE", "DO 10 J = 1, 2", "   10 N = N + 1"}, ""},
    {{"DO 10 I = 1, 3", "IF (I .EQ. 2) GO TO 10", "DO 10 J = 1, 2",
      "N = N + 1", "   10 END DO"}, ""},
    // still rejected: from outside every sharing loop, and into a loop
    // that does not share the label
    {{"GO TO 10", "DO 10 I = 1, 3", "DO 10 J = 1, 2", "   10 N = N + 1"},
     "line 1: branch to label 10 at line 4 jumps into the DO loop at line 2 "
     "from outside it"},
    {{"DO 20 I = 1, 3", "GO TO 10", "DO 10 J = 1, 2", "   10 N = N + 1",
      "   20 CONTINUE"},
     "line 2: branch to label 10 at line 4 jumps into the DO loop at line 3 "
     "from outside it"},
  });
}

TEST_F(ParserLabelTest, BranchesWithinAndOutOfBlocks) {
  expect_errors({
    {{"DO 20 I = 1, 3", "IF (I .EQ. 2) GO TO 20", "X = 1", "   20 CONTINUE"},
     ""},
    {{"DO 20 I = 1, 3", "IF (I .EQ. 2) GO TO 30", "   20 CONTINUE",
      "   30 CONTINUE"}, ""},
    {{"DO 10 I = 1, 3", "DO 10 J = 1, 3", "IF (J .EQ. 2) GO TO 10",
      "   10 CONTINUE"}, ""},
    {{"DO 20 I = 1, 3", "DO 10 J = 1, 3", "IF (J .EQ. 2) GO TO 15",
      "   10 CONTINUE", "   15 X = 1", "   20 CONTINUE"}, ""},
    {{"DO I = 1, 3", "GO TO 10", "   10 END DO"}, ""},
    {{"IF (X .GT. 0) THEN", "IF (Y .GT. 0) THEN", "GO TO 10", "END IF",
      "   10 Z = 1", "END IF"}, ""},
    // a labelled END IF is a Continue after the If: reachable from every
    // block of the IF and from around it (gfortran -std=legacy)
    {{"IF (X .GT. 0) THEN", "GO TO 10", "Y = 2", "   10 END IF"}, ""},
    {{"IF (X .GT. 0) THEN", "Y = 2", "ELSE", "GO TO 10", "   10 END IF"}, ""},
    {{"GO TO 10", "IF (X .GT. 0) THEN", "Y = 2", "   10 END IF"}, ""},
    {{"IF (X .GT. 0) THEN", "Y = 2", "   10 END IF", "GO TO 10"}, ""},
    {{"LOGICAL L", "IF (L) READ (5, *, END=10) X", "   10 CONTINUE"}, ""},
    // the target of an ASSIGN is checked against no block: the assigned
    // GO TO may be anywhere
    {{"ASSIGN 10 TO K", "GO TO K", "DO 30 I = 1, 3", "   10 X = 1",
      "   30 CONTINUE"}, ""},
  });
}

TEST_F(ParserLabelTest, LegacyProgramParses) {
  const char* dispatch[] = {
    "PROGRAM DISP", "INTEGER CODE, N", "DIMENSION X(100)", "COMMON /BLK/ X",
    "DATA N /0/", "    1 READ (5, 900, END=99, ERR=98) CODE",
    "  900 FORMAT (I3)", "GO TO (10, 20, 30, 40), CODE",
    "WRITE (6, 901) CODE", "  901 FORMAT (' BAD CODE ', I3)", "GO TO 1",
    "   10 N = N + 1", "GO TO 1", "   20 N = N - 1", "GO TO 1",
    "   30 IF (N) 31, 32, 33", "   31 WRITE (6, 902)",
    "  902 FORMAT (' NEG')", "GO TO 1", "   32 WRITE (6, 903)",
    "  903 FORMAT (' ZERO')", "GO TO 1", "   33 WRITE (6, 904) N",
    "  904 FORMAT (' POS ', I5)", "GO TO 1", "   40 DO 45 I = 1, N",
    "IF (X(I) .LT. 0.0) GO TO 45", "X(I) = SQRT(X(I))", "   45 CONTINUE",
    "GO TO 1", "   98 WRITE (6, 905)", "  905 FORMAT (' READ ERROR')",
    "   99 STOP", "END",
    "SUBROUTINE ITER(K)", "ASSIGN 10 TO IRET", "GO TO 100",
    "   10 ASSIGN 20 TO IRET", "GO TO 100", "   20 RETURN",
    "  100 K = K + 1", "GO TO IRET, (10, 20)", "END",
  };
  std::string text;
  for (const char* line : dispatch)
    text += source({line});
  EXPECT_EQ(error_of(text), "");
}

// ============================================================
// Performance
// ============================================================

TEST_F(ParserLabelTest, ManyLabelsAndReferencesParseFast) {
  // 99999 labels, each the target of a branch before it
  std::string labels;
  for (int i = 1; i <= 99999; ++i)
    labels += "      GO TO " + std::to_string(i) + "\n";
  for (int i = 1; i <= 99999; ++i) {
    std::string label = std::to_string(i);
    labels += std::string(5 - label.size(), ' ') + label + " CONTINUE\n";
  }
  labels += "      END\n";
  // 100000 branches out of 2000 nested DO loops and IF blocks
  std::string deep = "      LOGICAL L\n";
  for (int i = 0; i < 1000; ++i)
    deep += "      DO I" + std::to_string(i) + " = 1, 2\n"
            "      IF (L) THEN\n";
  for (int i = 0; i < 100000; ++i)
    deep += "      IF (L) GO TO 99999\n";
  for (int i = 0; i < 1000; ++i)
    deep += "      END IF\n      END DO\n";
  deep += "99999 CONTINUE\n      END\n";
  // a 20000-label computed GO TO into the same block
  std::string table = "      GO TO (1";
  for (int i = 2; i <= 20000; ++i)
    table += "\n     +," + std::to_string(i);
  table += "), I\n";
  for (int i = 1; i <= 20000; ++i) {
    std::string label = std::to_string(i);
    table += std::string(5 - label.size(), ' ') + label + " CONTINUE\n";
  }
  table += "      END\n";
  EXPECT_LT(parse_seconds(labels), 2.0);
  EXPECT_LT(parse_seconds(deep), 2.0);
  EXPECT_LT(parse_seconds(table), 2.0);
  // a branch into a deep block is found without walking the nesting
  std::string into = "      LOGICAL L\n      GO TO 10\n";
  for (int i = 0; i < 2000; ++i) into += "      IF (L) THEN\n";
  into += "   10 CONTINUE\n";
  for (int i = 0; i < 2000; ++i) into += "      END IF\n";
  into += "      END\n";
  EXPECT_EQ(error_of(into), "line 2: branch to label 10 at line 2003 jumps "
            "into the IF block at line 3 from outside it");
}

} // namespace f77i
