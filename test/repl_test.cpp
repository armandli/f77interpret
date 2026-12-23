#include <cstddef>

#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ast.h>
#include <config.h>
#include <exception.h>
#include <interactive_source_file.h>
#include <parser.h>
#include <repl.h>

// Interactive mode with --debug-parser (ADR-037): blocks of one session.

namespace f77i {

namespace {

struct ReplRun {
  std::string out;
  std::string err;
};

ReplRun run(const std::string& input) {
  Config config;
  config.debug_parser = true;
  std::istringstream in(input);
  std::ostringstream out;
  std::ostringstream err;
  run_repl(in, out, err, config);
  return ReplRun{out.str(), err.str()};
}

bool has(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

} // namespace

TEST(ReplTest, LinesBecomeFixedForm) {
  EXPECT_EQ(repl_line("X = 1"), "      X = 1");
  EXPECT_EQ(repl_line("   X = 1"), "      X = 1");
  EXPECT_EQ(repl_line("10 CONTINUE"), "   10 CONTINUE");
  EXPECT_EQ(repl_line(" 12345   X = 1"), "12345 X = 1");
  EXPECT_EQ(repl_line("10"), "   10 ");
  // not a label: six digits, or digits without a blank after them
  EXPECT_EQ(repl_line("123456 X"), "      123456 X");
  EXPECT_EQ(repl_line("1.5"), "      1.5");
}

TEST(ReplTest, BlocksParseAsOneSession) {
  ReplRun r = run("INTEGER N\nN = 3\n\nDO 10 I = 1, N\nPRINT *, I\n"
                  "10 CONTINUE\n\nGO TO 20\n20 CONTINUE\n");
  EXPECT_EQ(r.err, "");
  EXPECT_TRUE(has(r.out, "Decl { type=INTEGER, name=\"N\" }")) << r.out;
  EXPECT_TRUE(has(r.out, "Do { terminal=10 }")) << r.out;
  // N keeps its type in later blocks
  EXPECT_TRUE(has(r.out, "Var { name=\"N\", type=INTEGER }")) << r.out;
  EXPECT_TRUE(has(r.out, "Goto { labels=[20] }")) << r.out;
}

TEST(ReplTest, ErrorsDiscardTheBlockAndKeepTheSession) {
  ReplRun r = run(
      "INTEGER K\nX = (\n\n"          // discarded: K is not declared
      "REAL K\nK = 1.5\n\n"           // so K can be REAL now
      "30 CONTINUE\nY = )\n\n"        // discarded: label 30 is free again
      "30 CONTINUE\n\n"
      "GO TO 40\n\n"                  // labels resolve within the block
      "DO 50 I = 1, 2\n\n"            // constructs close within the block
      "END\n\n"
      "Z = 2\n");
  EXPECT_EQ(r.err,
            "error: line 2: unexpected end of statement\n"
            "error: line 8: unexpected ')'\n"
            "error: line 12: label 40 is never defined\n"
            "error: line 14: the DO loop at line 14 is not closed at the end "
            "of the block\n"
            "error: line 16: END statement in an interactive session (the "
            "session ends with the input)\n");
  EXPECT_TRUE(has(r.out, "Var { name=\"K\", type=REAL }")) << r.out;
  EXPECT_TRUE(has(r.out, "Continue { label=30 }")) << r.out;
  EXPECT_TRUE(has(r.out, "Var { name=\"Z\", type=REAL }")) << r.out;
  EXPECT_FALSE(has(r.out, "Decl { type=INTEGER, name=\"K\" }")) << r.out;
}

TEST(ReplTest, OrderRulesSpanBlocks) {
  ReplRun r = run("X = 1\n\nINTEGER I\n\nDATA Y /2.0/\n");
  EXPECT_EQ(r.err, "error: line 3: type statement cannot follow executable "
            "statements\n");
  EXPECT_TRUE(has(r.out, "Data")) << r.out;
}

TEST(ReplTest, UnitsInTheirOwnBlocks) {
  ReplRun r = run("SUBROUTINE S(A)\nA = 1\nEND\n\nCALL S(X)\n\n"
                  "FUNCTION F(X)\nF = X\nEND\nY = 1\n\n"
                  "PROGRAM P\nEND\n\nSUBROUTINE T\n");
  EXPECT_TRUE(has(r.out, "Sub { name=\"S\", params=[A] }")) << r.out;
  EXPECT_TRUE(has(r.out, "Call { name=\"S\", rtype=VOID }")) << r.out;
  EXPECT_FALSE(has(r.out, "Function { name=\"F\"")) << r.out;
  EXPECT_EQ(r.err,
            "error: line 10: statements after a program unit must start a "
            "new block\n"
            "error: line 12: PROGRAM statement in an interactive session "
            "(enter the main program's statements directly)\n"
            "error: line 15: missing END statement\n");
}

TEST(ReplTest, LexerErrorsAreReported) {
  ReplRun r = run("X = 'abc\n\nY = 1\n");
  EXPECT_TRUE(has(r.err, "unterminated character constant")) << r.err;
  EXPECT_TRUE(has(r.out, "Var { name=\"Y\", type=REAL }")) << r.out;
}

// CRLF input: a blank CRLF line ends a block (ADR-040)
TEST(ReplTest, CrlfInput) {
  ReplRun r = run("CHARACTER X\r\nX = 'A'\r\n\r\nY = 1\r\n");
  EXPECT_EQ(r.err, "");
  EXPECT_TRUE(has(r.out, "Lit { type=CHARACTER, value=\"'A'\" }")) << r.out;
  EXPECT_TRUE(has(r.out, "Var { name=\"Y\", type=REAL }")) << r.out;
  // lexer errors name the input line, 1-based
  EXPECT_EQ(run("X = 1\n\nY = 'abc\n").err,
            "error: line 3: unterminated character constant\n");
}

// a block that fails to lex still counts its lines for later blocks
TEST(ReplTest, LinesAfterFailedBlocks) {
  ReplRun r = run("J = 'AB\n\nK = 1 $\n\nINCLUDE 'k.inc'\n\nL = (\n");
  EXPECT_EQ(r.err,
            "error: line 1: unterminated character constant\n"
            "error: line 3: unexpected '$'\n"
            "error: line 5: INCLUDE is not supported in interactive mode\n"
            "error: line 7: unexpected end of statement\n");
}

// INCLUDE is not supported in interactive mode (ADR-038)
TEST(ReplTest, IncludeIsRejected) {
  ReplRun r = run("X = 1\n\nINCLUDE 'k.inc'\n\nY = 2\n");
  EXPECT_EQ(r.err, "error: line 3: INCLUDE is not supported in interactive "
            "mode\n");
  EXPECT_TRUE(has(r.out, "Var { name=\"Y\", type=REAL }")) << r.out;
}

TEST(ReplTest, ParseBlockReturnsTheNewStatements) {
  Config config;
  InteractiveSourceFile isf(config);
  Parser parser(isf.tokens());
  isf.append("      INTEGER N\n      N = 1\n");
  std::vector<const ASTNode*> first = parser.parse_block(0);
  ASSERT_EQ(first.size(), 2u);
  EXPECT_NE(dynamic_cast<const Decl*>(first[0]), nullptr);
  std::size_t mark = isf.tokens().size();
  isf.append("      N = N + 1\n");
  std::vector<const ASTNode*> second = parser.parse_block(mark);
  ASSERT_EQ(second.size(), 1u);
  EXPECT_NE(dynamic_cast<const Assign*>(second[0]), nullptr);
  ASSERT_NE(parser.session(), nullptr);
  EXPECT_EQ(parser.session()->body.stmts.size(), 3u);
  mark = isf.tokens().size();
  isf.append("      M = 2\n      N = (\n");
  EXPECT_THROW(parser.parse_block(mark), syntax_error);
  EXPECT_EQ(parser.session()->body.stmts.size(), 3u);
  // an empty block adds nothing
  EXPECT_TRUE(parser.parse_block(isf.tokens().size()).empty());
}

// The fixed-form blank rules apply to input lines too (ADR-043)
TEST(ReplTest, BlanksAreInsignificant) {
  ReplRun r = run("INTEGER I N T 9\nINT9 = 1 000\nDO 10 I = 1.10\n\n"
                  "REAL FUNCTION F(X)\nF = X\nEND\n\nGO TO 2 0\n20 CONTINUE\n");
  EXPECT_EQ(r.err, "");
  EXPECT_TRUE(has(r.out, "Decl { type=INTEGER, name=\"INT9\" }")) << r.out;
  EXPECT_TRUE(has(r.out, "Lit { type=INTEGER, value=\"1000\" }")) << r.out;
  EXPECT_TRUE(has(r.out, "Var { name=\"DO10I\", type=REAL }")) << r.out;
  EXPECT_TRUE(has(r.out, "Function { name=\"F\", params=[X], "
                         "return_type=REAL }")) << r.out;
}

// lexer-blank-followups: a block holds a unit only with an END statement,
// so without one INTEGER FUNCTIONA(N) declares the array FUNCTIONA, as in
// the body of a file's main program (ADR-037, ADR-043)
TEST(ReplTest, FunctionHeaderOnlyInABlockWithEnd) {
  ReplRun r = run("PARAMETER (N = 3)\n\n"
                  "INTEGER FUNCTIONB(N), M\n\n"
                  "INTEGER FUNCTIONA(N)\nFUNCTIONA(1) = 2\n\n"
                  "INTEGER FUNCTIONC(K)\nFUNCTIONC = K\nEND\n");
  EXPECT_EQ(r.err, "");
  EXPECT_TRUE(has(r.out, "Decl { type=INTEGER, name=\"FUNCTIONA\" }"))
      << r.out;
  EXPECT_TRUE(has(r.out, "Var { name=\"FUNCTIONA\", type=INTEGER }"))
      << r.out;
  EXPECT_TRUE(has(r.out, "Decl { type=INTEGER, name=\"FUNCTIONB\" }"))
      << r.out;
  EXPECT_TRUE(has(r.out, "Function { name=\"C\", params=[K], "
                         "return_type=INTEGER }"))
      << r.out;
  // a FUNCTION header without END is still one, and still incomplete
  EXPECT_EQ(run("FUNCTION F(X)\nF = X\n").err,
            "error: line 2: missing END statement\n");
}

// An EQUIVALENCE group of an earlier block is checked again when a later
// block adds the COMMON it conflicts with; the error names the group's line
// although that block's tokens are gone (they grow and move).
TEST(ReplTest, EquivalenceCheckedAgainstLaterCommon) {
  std::string input = "REAL XA, YB\nEQUIVALENCE (XA, YB)\n\n";
  for (int k = 0; k < 300; ++k)
    input += "INTEGER V" + std::to_string(k) + "\n";
  input += "COMMON /B/ XA, YB\n";
  ReplRun r = run(input);
  EXPECT_EQ(r.err, "error: line 2: EQUIVALENCE of 'YB' does not match the "
                   "ordering of COMMON /B/\n");
}

// A failed type statement does not leave a non-constant length allowed for
// a later IMPLICIT.
TEST(ReplTest, FailedLengthDoesNotLeakIntoLaterBlocks) {
  ReplRun r = run("SUBROUTINE S(N)\nCHARACTER*(N+) T\nEND\n\n"
                  "SUBROUTINE S2(N)\nIMPLICIT CHARACTER*(N) (C)\nEND\n");
  EXPECT_EQ(r.err, "error: line 2: unexpected ')'\n"
                   "error: line 6: CHARACTER length must be a constant "
                   "INTEGER expression\n");
}

// A later type or DIMENSION statement changes the sizes the storage check
// uses, so it reruns after such a block too.
TEST(ReplTest, StorageRecheckedAfterLaterTypeOrDimension) {
  const std::string groups = "COMMON /B/ A, B\nREAL Y(3)\n"
                             "EQUIVALENCE (A, Y(1)), (B, Y(2))\n\n";
  EXPECT_EQ(run(groups + "DOUBLE PRECISION A\n").err,
            "error: line 3: EQUIVALENCE of 'B' does not match the ordering "
            "of COMMON /B/\n");
  EXPECT_EQ(run(groups + "DIMENSION A(2)\n").err,
            "error: line 3: EQUIVALENCE of 'B' does not match the ordering "
            "of COMMON /B/\n");
}

} // namespace f77i
