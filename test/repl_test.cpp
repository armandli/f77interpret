#include <algorithm>
#include <cstddef>
#include <ctime>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ast.h>
#include <config.h>
#include <exception.h>
#include <interactive_source_file.h>
#include <parser.h>
#include <parser_fixture.h>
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

// The array bounds folded in a block are known in the next one: a chain of
// SIZE entered array by array takes about as long as arrays of constant size,
// also with blocks between them that hold only a comment or a unit.
TEST(ReplTest, ChainOfArrayBoundsOverBlocks) {
  std::clock_t times[2];
  for (int i = 0; i < 2; ++i) {
    std::string text = "DIMENSION A0(3)\n\n";
    for (int k = 1; k <= 1000; ++k)
      text += "DIMENSION A" + std::to_string(k) + "(" +
              (i == 0 ? "1+2" : "SIZE(A" + std::to_string(k - 1) + ")") +
              ")\n\n" +
              (k % 2 == 0 ? "! note\n\n" : "* note\n\n") +
              (k % 10 == 0 ? "SUBROUTINE S\nEND\n\n" : "");
    std::clock_t start = std::clock();
    ReplRun r = run(text + "DATA A1000(4) /1.0/\n");
    times[i] = std::clock() - start;
    EXPECT_EQ(r.err, "error: line 4303: DATA element of 'A1000' above the "
                     "array upper bound\n");
  }
  EXPECT_LT(times[1], 3 * times[0]);
}

// What is known of the bounds of a failed block goes with it: later nodes may
// stand where its nodes were.
TEST(ReplTest, BoundsOfFailedBlocksAreForgotten) {
  const std::string tail = ") /1.0/\n\n";
  std::string text = "DIMENSION X(SIZEOF(Y))\n\n";
  std::string errors;
  int line = 3;
  for (int k = 2; k <= 40; ++k) {
    // a block of statements or a unit, both with an error in the last line
    std::string n = std::to_string(k);
    std::string bad = "DIMENSION A(1+" + n + "), B(SIZE(A)), Y(2)\nZ = (\n";
    text += k % 2 == 0 ? "DIMENSION C(SIZE(X))\n" + bad + "\n"
                       : "SUBROUTINE S\n" + bad + "END\n\n";
    errors += "error: line " + std::to_string(line + 2) +
              ": unexpected end of statement\n";
    line += k % 2 == 0 ? 4 : 5;
    text += "DIMENSION D" + n + "(2+" + n + "), E" + n + "(SIZE(D" + n +
            "))\nDATA E" + n + "(" + std::to_string(k + 2) + tail +
            "DATA E" + n + "(" + std::to_string(k + 3) + tail;
    errors += "error: line " + std::to_string(line + 3) +
              ": DATA element of 'E" + n + "' above the array upper bound\n";
    line += 5;
  }
  // Y was never dimensioned
  errors += "error: line " + std::to_string(line) +
            ": DATA element of 'X' above the array upper bound\n";
  EXPECT_EQ(run(text + "DATA X(5" + tail).err, errors);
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

// A failed type statement does not leave a non-constant length for a later
// one.
TEST(ReplTest, FailedLengthDoesNotLeakIntoLaterBlocks) {
  ReplRun r = run("SUBROUTINE S(N)\nCHARACTER*(N+) T\nEND\n\n"
                  "SUBROUTINE S2(N)\nCHARACTER*(M) T*(N)\nEND\n");
  EXPECT_EQ(r.err, "error: line 2: unexpected ')'\n"
                   "error: line 6: 'M' in a CHARACTER length must be a "
                   "constant, dummy argument or COMMON variable\n");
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

// Statements that leave the names in COMMON and EQUIVALENCE alone do not
// rerun the check: with many groups such a block costs no more than one of
// an assignment (a rerun makes it 3 times as slow).
TEST(ReplTest, StorageNotRecheckedAfterUnrelatedStatements) {
  std::string groups = "DIMENSION A(9)\n";
  for (int i = 0; i < 500; ++i)
    groups += "EQUIVALENCE (A(1), X), (A(2), Y), (A(3), Z), (A(4), W)\n";
  auto session = [&](const std::string& before, const std::string& after) {
    std::string text = groups + "\n";
    for (int i = 0; i < 200; ++i)
      text += before + std::to_string(i) + after + "\n\n";
    return text;
  };
  std::string other = session("K", " = 1");
  std::string type = session("INTEGER K", "");
  std::string dimension = session("DIMENSION K", "(3)");
  EXPECT_EQ(run(type).err + run(dimension).err, "");
  double assignment = std::numeric_limits<double>::infinity();
  double slowest = assignment;
  for (int i = 0; i < 10; ++i) {
    assignment = std::min(
        assignment, parser_test::cpu_seconds([&] { run(other); }, 1));
    slowest = std::min(slowest, std::max(
        parser_test::cpu_seconds([&] { run(type); }, 1),
        parser_test::cpu_seconds([&] { run(dimension); }, 1)));
    if (slowest < 2 * assignment) break;
  }
  EXPECT_LT(slowest, 2 * assignment);
}

// The session is one program unit: a name is a function or a subroutine in
// all its blocks; a failed block leaves no mark.
TEST(ReplTest, CallAndFunctionReferenceAcrossBlocks) {
  ReplRun r = run("X = F(1.0)\n\nCALL F(Y)\n\nCALL G\nX = +\n\n"
                  "X = G(1.0)\n\nCALL H\n\nX = H(1.0)\n");
  EXPECT_EQ(r.err, "error: line 3: 'F' is a function, not a subroutine\n"
                   "error: line 6: unexpected end of statement\n"
                   "error: line 12: 'H' is a subroutine and cannot be used "
                   "in an expression\n");
  // substring bounds of an EQUIVALENCE are checked at the end of its block
  // and again when a later block changes the length
  r = run("IMPLICIT CHARACTER*10 (C)\nEQUIVALENCE (C(1:4), D)\n\n"
          "CHARACTER*2 C\n\nCHARACTER*8 C\n");
  EXPECT_EQ(r.err, "error: line 2: substring end index 4 exceeds the length "
                   "2 of the string\n");
}

// A continuation line is typed as in a file: columns 1-5 blank, column 6
// neither blank nor zero (ADR-037); it may not start a block.
TEST(ReplTest, ContinuationLines) {
  EXPECT_EQ(repl_line("     +(1:1) = 'X'"), "     +(1:1) = 'X'");
  // a zero in column 6 marks an initial line, as in a file
  EXPECT_EQ(repl_line("     0X = 1"), "     0X = 1");
  EXPECT_EQ(repl_line("\t1 2"), "\t1 2");
  // a TAB after blanks in columns 1-6 too, as in a file; a label before
  // the TAB is a labelled statement
  EXPECT_EQ(repl_line("  \t10 CONTINUE"), "  \t10 CONTINUE");
  EXPECT_EQ(repl_line("\t10 CONTINUE"), "\t10 CONTINUE");
  EXPECT_EQ(repl_line("10\tCONTINUE"), "   10 CONTINUE");
  // a label and the zero of an initial line in column 6, a '*' comment
  // line: as typed; 'C' in column 1 starts a statement (C = 1)
  EXPECT_EQ(repl_line("1    0X = 2"), "1    0X = 2");
  EXPECT_EQ(repl_line("* note"), "* note");
  EXPECT_EQ(repl_line("C = 1"), "      C = 1");
  // a '!' in column 6 starting a block is a comment line, as in a file
  ReplRun c = run("     ! note\nX = 1\n* note\n1    0Y = 2\n\n"
                  "     ! c\n     + W = 1\n");
  EXPECT_EQ(c.err, "");
  EXPECT_TRUE(has(c.out, "Var { name=\"Y\", type=REAL }")) << c.out;
  // and continuation lines continue that line with no code
  EXPECT_TRUE(has(c.out, "Var { name=\"W\", type=REAL }")) << c.out;
  ReplRun r = run("CHARACTER*2 XA\nXA\n     +(1:1) = 'X'\n\n"
                  "Y = 1 +\n     $ 2\n\n"
                  "     +Z = 3\n\nW = 4\n\n"
                  "     0V = 5\n\nU = 6 +\n\t1 7\n\n"
                  // a '!' comment line between a line and its continuation
                  "S = 9 +\n! c\n     + 10\n\n"
                  // five blanks and a statement: a continuation line
                  "     T = 8\n");
  EXPECT_EQ(r.err, "error: line 8: continuation line without a statement "
                   "to continue\n"
                   "error: line 21: continuation line without a statement "
                   "to continue\n");
  EXPECT_TRUE(has(r.out, "Var { name=\"V\", type=REAL }")) << r.out;
  EXPECT_TRUE(has(r.out, "Lit { type=INTEGER, value=\"7\" }")) << r.out;
  EXPECT_TRUE(has(r.out, "Lit { type=INTEGER, value=\"10\" }")) << r.out;
  EXPECT_TRUE(has(r.out, "Var { name=\"XA\", type=CHARACTER*2 }")) << r.out;
  EXPECT_TRUE(has(r.out, "Lit { type=INTEGER, value=\"2\" }")) << r.out;
  EXPECT_FALSE(has(r.out, "name=\"Z\"")) << r.out;
  EXPECT_TRUE(has(r.out, "Var { name=\"W\", type=REAL }")) << r.out;
}

// Interactive lines have no length limit (README: the relaxed interpreter
// mode); a file's lines end at column 72 (ADR-037).
TEST(ReplTest, NoLineLengthLimit) {
  std::string sum = "1";
  for (int k = 0; k < 40; ++k) sum += " + 1";
  ReplRun r = run("X = " + sum + " + 2000\n\n"
                  "INCLUDE                                                  "
                  "                  'k.inc'\n");
  EXPECT_TRUE(has(r.out, "Lit { type=INTEGER, value=\"2000\" }")) << r.out;
  EXPECT_EQ(r.err, "error: line 3: INCLUDE is not supported in interactive "
                   "mode\n");
  // character, Hollerith and FORMAT text past column 72
  const std::string a80(80, 'A');
  r = run("CHARACTER*100 C\nC = '" + a80 + "'\nI = 80H" + a80 + "\n"
          "WRITE (6, 10)\n10 FORMAT (1X, '" + a80 + "', 3HXYZ)\n");
  EXPECT_EQ(r.err, "");
  EXPECT_TRUE(has(r.out, "Lit { type=CHARACTER*80, value=\"'" + a80 +
                         "'\" }")) << r.out;
  EXPECT_TRUE(has(r.out, "Lit { type=CHARACTER*80, value=\"80H" + a80 +
                         "\" }")) << r.out;
  EXPECT_TRUE(has(r.out, "Format { text=\"(1X, '" + a80 + "', 3HXYZ)\""))
      << r.out;
  // a constant continued on the next line still pads to column 72: B is
  // in column 13, 59 blanks follow it, then CD (CHARACTER*63)
  r = run("CHARACTER*80 C\nC = 'AB\n     +CD'\n");
  EXPECT_EQ(r.err, "");
  EXPECT_TRUE(has(r.out, "Lit { type=CHARACTER*63, value=\"'AB" +
                         std::string(59, ' ') + "CD'\" }")) << r.out;
}

// A label reference resolves within its block: a later block may branch
// back to an earlier block's label, not forward to a label it has yet to
// see (the interpreter runs each block as it arrives, ADR-037).
TEST(ReplTest, LabelsAcrossBlocks) {
  ReplRun r = run("77 CONTINUE\n\nGO TO 77\n\nGO TO 78\n\n78 CONTINUE\n");
  EXPECT_EQ(r.err, "error: line 5: label 78 is never defined\n");
  EXPECT_TRUE(has(r.out, "Goto { labels=[77] }")) << r.out;
  EXPECT_TRUE(has(r.out, "Continue { label=78 }")) << r.out;
}

// Names keep their meaning across the blocks of a session, the end of a block
// is the end of the unit to a name passed without a type, and there is no
// check of undefined global names (ADR-035).
TEST(ReplTest, ProceduresAcrossBlocks) {
  EXPECT_EQ(run("F = 1\n\nX = F(1.0)\n").err,
            "error: line 3: 'F' is a variable, not a function or array\n");
  EXPECT_EQ(run("X = DERF(1D0)\n\nCALL T(DERF)\n").err,
            "error: line 3: intrinsic 'DERF' is not allowed as an actual "
            "argument\n");
  EXPECT_EQ(run("IMPLICIT NONE\nCALL T(F)\nCALL F(1)\n\nCALL T(F)\n").err,
            "");
  EXPECT_EQ(run("IMPLICIT NONE\nCALL T(F)\n\nCALL F(1)\n").err,
            "error: line 2: symbol 'F' has no IMPLICIT type\n");
  EXPECT_EQ(run("X = F(1.0)\n\nSUBROUTINE Q\nCALL F(1.0)\nEND\n").err, "");
}

// The Fortran 90 END forms end units in blocks too and are rejected among
// the session's statements like END.
TEST(ReplTest, EndStatementForms) {
  ReplRun r = run("SUBROUTINE S\nEND SUBROUTINE S\n\n"
                  "INTEGER FUNCTION F(X)\nF = 1\nEND FUNCTION\n\n"
                  "X = 1\nEND PROGRAM\n");
  EXPECT_TRUE(has(r.out, "Sub { name=\"S\" }")) << r.out;
  EXPECT_TRUE(has(r.out, "Function { name=\"F\", params=[X], "
                         "return_type=INTEGER }")) << r.out;
  EXPECT_EQ(r.err, "error: line 9: END statement in an interactive session "
                   "(the session ends with the input)\n");
}

// Deep input in a block (ADR-045): an expression nested past
// Parser::MAX_NESTING levels is an error that discards its block; a deep
// DO WHILE nest prints and the session frees it at the end.
TEST(ReplTest, DeepNesting) {
  const int max = Parser::MAX_NESTING;
  std::string ok = "X = " + std::string(max, '(') + "1" +
                   std::string(max, ')');
  std::string deep = "Y = " + std::string(50000, '(') + "1" +
                     std::string(50000, ')');
  std::string loops;
  for (int i = 0; i < 5000; ++i)
    loops += "DO WHILE (.TRUE.)\n";
  loops += "Z = 1\n";
  for (int i = 0; i < 5000; ++i)
    loops += "END DO\n";
  ReplRun r = run(ok + "\n\n" + deep + "\n\n" + loops + "\nW = 2\n");
  EXPECT_EQ(r.err, "error: line 3: expression nested too deeply (limit 512)\n");
  EXPECT_TRUE(has(r.out, "Var { name=\"X\", type=REAL }")) << r.out;
  EXPECT_FALSE(has(r.out, "Var { name=\"Y\", type=REAL }"));
  // the block's DoWhile at depth 0, loop k's body at 3 k + 2
  EXPECT_TRUE(has(r.out, "[15000] Assign\n"));
  EXPECT_TRUE(has(r.out, "[15002] Var { name=\"Z\", type=REAL }\n"));
  EXPECT_TRUE(has(r.out, "Var { name=\"W\", type=REAL }"));
}

} // namespace f77i
