#include <gtest/gtest.h>
#include <lexer.h>
#include <exception.h>
#include <list>
#include <string>
#include <string_view>
#include <vector>

using namespace f77i;

// 6-space prefix + code + newline: standard fixed-format F77 line with no label/continuation
static std::string fmtLine(const std::string& code) {
  return "      " + code + "\n";
}

// label(up to 5 chars, right-padded) + space(col 6) + code + newline
static std::string fmtLabel(const std::string& label, const std::string& code) {
  std::string line = label;
  while (line.size() < 5) line += ' ';
  line += ' '; // col 5: no continuation
  line += code + "\n";
  return line;
}

class LexerTest : public ::testing::Test {
protected:
  Config cfg; // defaults: SCSrcCol=6, SCMaxCol=71, codepoint=ASCII
};

// ============================================================
// Keywords
// ============================================================

TEST_F(LexerTest, TokenINTEGER) {
  Lexer lex(cfg);
  std::string src = fmtLine("INTEGER");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 2u);
  EXPECT_EQ(toks[0].type, TT::INTEGER);
  EXPECT_EQ(toks[0].value, "INTEGER");
}

TEST_F(LexerTest, TokenREAL) {
  Lexer lex(cfg);
  std::string src = fmtLine("REAL");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::REAL);
}

TEST_F(LexerTest, TokenDOUBLE) {
  Lexer lex(cfg);
  std::string src = fmtLine("DOUBLE");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::DOUBLE);
}

TEST_F(LexerTest, TokenCOMPLEX) {
  Lexer lex(cfg);
  std::string src = fmtLine("COMPLEX");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::COMPLEX);
}

TEST_F(LexerTest, TokenLOGICAL) {
  Lexer lex(cfg);
  std::string src = fmtLine("LOGICAL");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::LOGICAL);
}

TEST_F(LexerTest, TokenCHARACTER) {
  Lexer lex(cfg);
  std::string src = fmtLine("CHARACTER");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::CHARACTER);
}

TEST_F(LexerTest, TokenIF) {
  Lexer lex(cfg);
  std::string src = fmtLine("IF (X)");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::IF);
}

TEST_F(LexerTest, TokenTHEN) {
  Lexer lex(cfg);
  std::string src = fmtLine("IF (X) THEN");
  auto toks = lex.tokenize(src);
  // IF LPAREN X RPAREN THEN NEWLINE EOF
  ASSERT_GE(toks.size(), 5u);
  EXPECT_EQ(toks[4].type, TT::THEN);
}

TEST_F(LexerTest, TokenELSE) {
  Lexer lex(cfg);
  std::string src = fmtLine("ELSE");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::ELSE);
}

TEST_F(LexerTest, TokenELSEIF) {
  Lexer lex(cfg);
  std::string src = fmtLine("ELSEIF");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::ELSEIF);
}

TEST_F(LexerTest, TokenENDIF) {
  Lexer lex(cfg);
  std::string src = fmtLine("ENDIF");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::ENDIF);
}

TEST_F(LexerTest, TokenDO) {
  Lexer lex(cfg);
  std::string src = fmtLine("DO");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::DO);
}

TEST_F(LexerTest, TokenENDDO) {
  Lexer lex(cfg);
  std::string src = fmtLine("ENDDO");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::ENDDO);
}

TEST_F(LexerTest, TokenCONTINUE) {
  Lexer lex(cfg);
  std::string src = fmtLine("CONTINUE");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::CONTINUE);
}

TEST_F(LexerTest, TokenGOTO) {
  Lexer lex(cfg);
  std::string src = fmtLine("GOTO 100");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::GOTO);
}

TEST_F(LexerTest, TokenSTOP) {
  Lexer lex(cfg);
  std::string src = fmtLine("STOP");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::STOP);
}

TEST_F(LexerTest, TokenPAUSE) {
  Lexer lex(cfg);
  std::string src = fmtLine("PAUSE");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::PAUSE);
}

TEST_F(LexerTest, TokenEND) {
  Lexer lex(cfg);
  std::string src = fmtLine("END");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::END);
}

TEST_F(LexerTest, TokenPROGRAM) {
  Lexer lex(cfg);
  std::string src = fmtLine("PROGRAM MAIN");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::PROGRAM);
}

TEST_F(LexerTest, TokenSUBROUTINE) {
  Lexer lex(cfg);
  std::string src = fmtLine("SUBROUTINE FOO");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::SUBROUTINE);
}

TEST_F(LexerTest, TokenFUNCTION) {
  Lexer lex(cfg);
  std::string src = fmtLine("FUNCTION BAR");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::FUNCTION);
}

TEST_F(LexerTest, TokenBLOCKDATA) {
  Lexer lex(cfg);
  // "BLOCK DATA" is merged into one compound keyword token
  std::string src = fmtLine("BLOCK DATA");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::BLOCKDATA);
}

TEST_F(LexerTest, TokenDATA) {
  Lexer lex(cfg);
  std::string src = fmtLine("DATA X /1/");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::DATA);
}

TEST_F(LexerTest, TokenREAD) {
  Lexer lex(cfg);
  std::string src = fmtLine("READ *,X");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::READ);
}

TEST_F(LexerTest, TokenWRITE) {
  Lexer lex(cfg);
  std::string src = fmtLine("WRITE (*,*)");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::WRITE);
}

TEST_F(LexerTest, TokenPRINT) {
  Lexer lex(cfg);
  std::string src = fmtLine("PRINT *,X");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::PRINT);
}

TEST_F(LexerTest, TokenTYPE) {
  Lexer lex(cfg);
  std::string src = fmtLine("TYPE *,X");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::TYPE);
}

TEST_F(LexerTest, TokenOPEN) {
  Lexer lex(cfg);
  std::string src = fmtLine("OPEN (10)");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::OPEN);
}

TEST_F(LexerTest, TokenCLOSE) {
  Lexer lex(cfg);
  std::string src = fmtLine("CLOSE (10)");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::CLOSE);
}

TEST_F(LexerTest, TokenREWIND) {
  Lexer lex(cfg);
  std::string src = fmtLine("REWIND 10");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::REWIND);
}

TEST_F(LexerTest, TokenBACKSPACE) {
  Lexer lex(cfg);
  std::string src = fmtLine("BACKSPACE 10");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::BACKSPACE);
}

TEST_F(LexerTest, TokenENDFILE) {
  Lexer lex(cfg);
  std::string src = fmtLine("ENDFILE 10");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::ENDFILE);
}

TEST_F(LexerTest, TokenFORMAT) {
  Lexer lex(cfg);
  std::string src = fmtLine("FORMAT (I10)");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::FORMAT);
}

TEST_F(LexerTest, TokenCOMMON) {
  Lexer lex(cfg);
  std::string src = fmtLine("COMMON X");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::COMMON);
}

TEST_F(LexerTest, TokenEQUIVALENCE) {
  Lexer lex(cfg);
  std::string src = fmtLine("EQUIVALENCE (X,Y)");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::EQUIVALENCE);
}

TEST_F(LexerTest, TokenEXTERNAL) {
  Lexer lex(cfg);
  std::string src = fmtLine("EXTERNAL FOO");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::EXTERNAL);
}

TEST_F(LexerTest, TokenINTRINSIC) {
  Lexer lex(cfg);
  std::string src = fmtLine("INTRINSIC ABS");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::INTRINSIC);
}

TEST_F(LexerTest, TokenSAVE) {
  Lexer lex(cfg);
  std::string src = fmtLine("SAVE X");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::SAVE);
}

TEST_F(LexerTest, TokenPARAMETER) {
  Lexer lex(cfg);
  std::string src = fmtLine("PARAMETER (PI=3)");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::PARAMETER);
}

TEST_F(LexerTest, TokenIMPLICIT) {
  Lexer lex(cfg);
  std::string src = fmtLine("IMPLICIT NONE");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::IMPLICIT);
}

TEST_F(LexerTest, TokenDIMENSION) {
  Lexer lex(cfg);
  std::string src = fmtLine("DIMENSION A(10)");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::DIMENSION);
}

TEST_F(LexerTest, TokenNONE) {
  Lexer lex(cfg);
  // IMPLICIT NONE: second token is NONE
  std::string src = fmtLine("IMPLICIT NONE");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::NONE);
}

TEST_F(LexerTest, TokenENTRY) {
  Lexer lex(cfg);
  std::string src = fmtLine("ENTRY FOO");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::ENTRY);
}

TEST_F(LexerTest, TokenINCLUDE) {
  Lexer lex(cfg);
  std::string src = fmtLine("INCLUDE 'FILE.F'");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::INCLUDE);
}

TEST_F(LexerTest, TokenCALL) {
  Lexer lex(cfg);
  std::string src = fmtLine("CALL FOO");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::CALL);
}

TEST_F(LexerTest, TokenRETURN) {
  Lexer lex(cfg);
  std::string src = fmtLine("RETURN");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::RETURN);
}

// ============================================================
// Operators
// ============================================================

TEST_F(LexerTest, TokenPLUS) {
  Lexer lex(cfg);
  // "X+Y": IDENTIFIER PLUS IDENTIFIER NEWLINE EOF
  std::string src = fmtLine("X+Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::PLUS);
  EXPECT_EQ(toks[1].value, "+");
}

TEST_F(LexerTest, TokenMINUS) {
  Lexer lex(cfg);
  std::string src = fmtLine("X-Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::MINUS);
  EXPECT_EQ(toks[1].value, "-");
}

TEST_F(LexerTest, TokenSTAR) {
  Lexer lex(cfg);
  std::string src = fmtLine("X*Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::STAR);
  EXPECT_EQ(toks[1].value, "*");
}

TEST_F(LexerTest, TokenSLASH) {
  Lexer lex(cfg);
  std::string src = fmtLine("X/Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::SLASH);
  EXPECT_EQ(toks[1].value, "/");
}

TEST_F(LexerTest, TokenDSTAR) {
  Lexer lex(cfg);
  std::string src = fmtLine("X**Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::DSTAR);
  EXPECT_EQ(toks[1].value, "**");
}

TEST_F(LexerTest, TokenDSLASH) {
  Lexer lex(cfg);
  std::string src = fmtLine("X//Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::DSLASH);
  EXPECT_EQ(toks[1].value, "//");
}

// ============================================================
// Assignment
// ============================================================

TEST_F(LexerTest, TokenEQUALS) {
  Lexer lex(cfg);
  std::string src = fmtLine("X=1");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::EQUALS);
  EXPECT_EQ(toks[1].value, "=");
}

// ============================================================
// Relational operators
// ============================================================

TEST_F(LexerTest, TokenEQ) {
  Lexer lex(cfg);
  std::string src = fmtLine("X .EQ. Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::EQ);
  EXPECT_EQ(toks[1].value, ".EQ.");
}

TEST_F(LexerTest, TokenNE) {
  Lexer lex(cfg);
  std::string src = fmtLine("X .NE. Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::NE);
  EXPECT_EQ(toks[1].value, ".NE.");
}

TEST_F(LexerTest, TokenLT) {
  Lexer lex(cfg);
  std::string src = fmtLine("X .LT. Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::LT);
  EXPECT_EQ(toks[1].value, ".LT.");
}

TEST_F(LexerTest, TokenLE) {
  Lexer lex(cfg);
  std::string src = fmtLine("X .LE. Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::LE);
  EXPECT_EQ(toks[1].value, ".LE.");
}

TEST_F(LexerTest, TokenGT) {
  Lexer lex(cfg);
  std::string src = fmtLine("X .GT. Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::GT);
  EXPECT_EQ(toks[1].value, ".GT.");
}

TEST_F(LexerTest, TokenGE) {
  Lexer lex(cfg);
  std::string src = fmtLine("X .GE. Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::GE);
  EXPECT_EQ(toks[1].value, ".GE.");
}

// ============================================================
// Logical operators
// ============================================================

TEST_F(LexerTest, TokenAND) {
  Lexer lex(cfg);
  std::string src = fmtLine("X .AND. Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::AND);
  EXPECT_EQ(toks[1].value, ".AND.");
}

TEST_F(LexerTest, TokenOR) {
  Lexer lex(cfg);
  std::string src = fmtLine("X .OR. Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::OR);
  EXPECT_EQ(toks[1].value, ".OR.");
}

TEST_F(LexerTest, TokenNOT) {
  Lexer lex(cfg);
  // ".NOT. X": NOT IDENTIFIER NEWLINE EOF
  std::string src = fmtLine(".NOT. X");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 2u);
  EXPECT_EQ(toks[0].type, TT::NOT);
  EXPECT_EQ(toks[0].value, ".NOT.");
}

TEST_F(LexerTest, TokenEQV) {
  Lexer lex(cfg);
  std::string src = fmtLine("X .EQV. Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::EQV);
  EXPECT_EQ(toks[1].value, ".EQV.");
}

TEST_F(LexerTest, TokenNEQV) {
  Lexer lex(cfg);
  std::string src = fmtLine("X .NEQV. Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::NEQV);
  EXPECT_EQ(toks[1].value, ".NEQV.");
}

// ============================================================
// Logical literals
// ============================================================

TEST_F(LexerTest, TokenTRUE) {
  Lexer lex(cfg);
  std::string src = fmtLine("X = .TRUE.");
  auto toks = lex.tokenize(src);
  // IDENTIFIER EQUALS TRUE NEWLINE EOF
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::TRUE);
  EXPECT_EQ(toks[2].value, ".TRUE.");
}

TEST_F(LexerTest, TokenFALSE) {
  Lexer lex(cfg);
  std::string src = fmtLine("X = .FALSE.");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::FALSE);
  EXPECT_EQ(toks[2].value, ".FALSE.");
}

// ============================================================
// Punctuation
// ============================================================

TEST_F(LexerTest, TokenLPAREN) {
  Lexer lex(cfg);
  // "(X)": LPAREN IDENTIFIER RPAREN (not a complex literal; X is not a number)
  std::string src = fmtLine("(X)");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[0].type, TT::LPAREN);
  EXPECT_EQ(toks[0].value, "(");
}

TEST_F(LexerTest, TokenRPAREN) {
  Lexer lex(cfg);
  std::string src = fmtLine("(X)");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::RPAREN);
  EXPECT_EQ(toks[2].value, ")");
}

TEST_F(LexerTest, TokenCOMMA) {
  Lexer lex(cfg);
  // "X,Y": IDENTIFIER COMMA IDENTIFIER NEWLINE EOF
  std::string src = fmtLine("X,Y");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::COMMA);
  EXPECT_EQ(toks[1].value, ",");
}

TEST_F(LexerTest, TokenCOLON) {
  Lexer lex(cfg);
  // "X(1:5)": IDENTIFIER LPAREN INT_LITERAL COLON INT_LITERAL RPAREN NEWLINE EOF
  std::string src = fmtLine("X(1:5)");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 5u);
  EXPECT_EQ(toks[3].type, TT::COLON);
  EXPECT_EQ(toks[3].value, ":");
}

TEST_F(LexerTest, TokenSEMICOLON) {
  Lexer lex(cfg);
  // "X=1;Y=2": IDENTIFIER EQUALS INT_LITERAL SEMICOLON ...
  std::string src = fmtLine("X=1;Y=2");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 4u);
  EXPECT_EQ(toks[3].type, TT::SEMICOLON);
  EXPECT_EQ(toks[3].value, ";");
}

// Note: SQUOTE and DQUOTE are defined in TT but are not produced by the lexer;
// quoted strings are always emitted as CHR_LITERAL regardless of delimiter.

// ============================================================
// Literals
// ============================================================

TEST_F(LexerTest, TokenINT_LITERAL) {
  Lexer lex(cfg);
  std::string src = fmtLine("X = 42");
  auto toks = lex.tokenize(src);
  // IDENTIFIER EQUALS INT_LITERAL NEWLINE EOF
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::INT_LITERAL);
  EXPECT_EQ(toks[2].value, "42");
}

TEST_F(LexerTest, TokenDBL_LITERAL) {
  Lexer lex(cfg);
  std::string src = fmtLine("X = 1.5D10");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::DBL_LITERAL);
  EXPECT_EQ(toks[2].value, "1.5D10");
}

TEST_F(LexerTest, TokenRL_LITERAL) {
  Lexer lex(cfg);
  std::string src = fmtLine("X = 3.14");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::RL_LITERAL);
  EXPECT_EQ(toks[2].value, "3.14");
}

TEST_F(LexerTest, TokenCMPX_LITERAL) {
  Lexer lex(cfg);
  // "(1.5, -2.0)" is a single CMPX_LITERAL token
  std::string src = fmtLine("X = (1.5, -2.0)");
  auto toks = lex.tokenize(src);
  // IDENTIFIER EQUALS CMPX_LITERAL NEWLINE EOF
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::CMPX_LITERAL);
  EXPECT_EQ(toks[2].value, "(1.5,-2.0)"); // blanks removed (ADR-043)
}

TEST_F(LexerTest, TokenCHR_LITERAL) {
  Lexer lex(cfg);
  std::string src = fmtLine("X = 'HELLO'");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::CHR_LITERAL);
  EXPECT_EQ(toks[2].value, "'HELLO'");
}

// ============================================================
// Structural
// ============================================================

TEST_F(LexerTest, TokenLABEL) {
  Lexer lex(cfg);
  // "100   STOP": cols 0-2 = "100", cols 3-5 = spaces, cols 6+ = "STOP"
  std::string src = fmtLabel("100", "STOP");
  auto toks = lex.tokenize(src);
  // LABEL STOP NEWLINE EOF
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[0].type, TT::LABEL);
  EXPECT_EQ(toks[0].value, "100");
  EXPECT_EQ(toks[1].type, TT::STOP);
}

TEST_F(LexerTest, TokenIDENTIFIER) {
  Lexer lex(cfg);
  std::string src = fmtLine("MYVAR");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 2u);
  EXPECT_EQ(toks[0].type, TT::IDENTIFIER);
  EXPECT_EQ(toks[0].value, "MYVAR");
}

TEST_F(LexerTest, TokenNEWLINE) {
  Lexer lex(cfg);
  // Any statement ends with a NEWLINE before EOF
  std::string src = fmtLine("X");
  auto toks = lex.tokenize(src);
  lex.append_eof(toks);
  // IDENTIFIER NEWLINE EOF
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[1].type, TT::NEWLINE);
}

TEST_F(LexerTest, TokenEND_OF_FILE) {
  Lexer lex(cfg);
  std::string src = fmtLine("X");
  auto toks = lex.tokenize(src);
  lex.append_eof(toks);
  ASSERT_GE(toks.size(), 1u);
  EXPECT_EQ(toks.back().type, TT::END_OF_FILE);
}

TEST_F(LexerTest, TokenUNKNOWN) {
  Lexer lex(cfg);
  // "@#" are both unrecognized; greedy merging produces one UNKNOWN token
  std::string src = fmtLine("@#");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 2u);
  EXPECT_EQ(toks[0].type, TT::UNKNOWN);
  EXPECT_EQ(toks[0].value, "@#");
}

// ============================================================
// Additional behavior tests
// ============================================================

TEST_F(LexerTest, UnknownGreedyMerge) {
  Lexer lex(cfg);
  // Multiple consecutive unknown characters → single UNKNOWN token
  // '@' is unknown; '!' ends the comment scan; '@%' should merge into one token
  std::string src = fmtLine("@%");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 2u);
  EXPECT_EQ(toks[0].type, TT::UNKNOWN);
  EXPECT_EQ(toks[0].value, "@%");
}

TEST_F(LexerTest, OobErrorThrows) {
  Lexer lex(cfg);
  // 6 spaces + 66 'X's + 'Y' = 73 chars; index 72 ('Y') > SCMaxCol(71) → oob_error
  std::string src = "      " + std::string(66, 'X') + "Y\n";
  EXPECT_THROW(lex.tokenize(src), oob_error);
}

TEST_F(LexerTest, OobNoThrowTrailingSpace) {
  Lexer lex(cfg);
  // Beyond SCMaxCol but only spaces → no exception
  std::string src = "      " + std::string(66, 'X') + " \n";
  EXPECT_NO_THROW(lex.tokenize(src));
}

TEST_F(LexerTest, CommentLineCSkipped) {
  Lexer lex(cfg);
  // Comment line (starts with 'C') produces no tokens except from other lines
  std::string src = "C THIS IS A COMMENT\n      X\n";
  auto toks = lex.tokenize(src);
  lex.append_eof(toks);
  // Only X line tokens: IDENTIFIER NEWLINE EOF
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[0].type, TT::IDENTIFIER);
  EXPECT_EQ(toks[0].value, "X");
}

TEST_F(LexerTest, CommentLineLowercaseCSkipped) {
  Lexer lex(cfg);
  std::string src = "c another comment\n      Y\n";
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::IDENTIFIER);
  EXPECT_EQ(toks[0].value, "Y");
}

TEST_F(LexerTest, CommentLineStarSkipped) {
  Lexer lex(cfg);
  std::string src = "* star comment\n      Z\n";
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::IDENTIFIER);
  EXPECT_EQ(toks[0].value, "Z");
}

TEST_F(LexerTest, InlineCommentStripped) {
  Lexer lex(cfg);
  // "X = 1 ! this is inline comment" → only X, =, 1 are tokenized
  std::string src = fmtLine("X = 1 ! ignored");
  auto toks = lex.tokenize(src);
  // IDENTIFIER EQUALS INT_LITERAL NEWLINE EOF
  ASSERT_GE(toks.size(), 4u);
  EXPECT_EQ(toks[0].type, TT::IDENTIFIER);
  EXPECT_EQ(toks[1].type, TT::EQUALS);
  EXPECT_EQ(toks[2].type, TT::INT_LITERAL);
  EXPECT_EQ(toks[3].type, TT::NEWLINE);
}

TEST_F(LexerTest, InlineCommentInsideStringKept) {
  Lexer lex(cfg);
  // '!' inside a character constant is text; the one after it is a comment
  std::string src = fmtLine("X = 'A!B' ! c");
  auto toks = lex.tokenize(src);
  ASSERT_EQ(toks.size(), 4u);
  EXPECT_EQ(toks[2].type, TT::CHR_LITERAL);
  EXPECT_EQ(toks[2].value, "'A!B'");
  EXPECT_EQ(toks[3].type, TT::NEWLINE);
}

TEST_F(LexerTest, CaseInsensitiveKeyword) {
  Lexer lex(cfg);
  // "integer" (lowercase) → TT::INTEGER, value preserves original case
  std::string src = fmtLine("integer");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 2u);
  EXPECT_EQ(toks[0].type, TT::INTEGER);
  EXPECT_EQ(toks[0].value, "integer");
}

TEST_F(LexerTest, CaseInsensitiveMixed) {
  Lexer lex(cfg);
  std::string src = fmtLine("InTeGeR");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[0].type, TT::INTEGER);
  EXPECT_EQ(toks[0].value, "InTeGeR");
}

TEST_F(LexerTest, ContinuationLineSharedLlno) {
  Lexer lex(cfg);
  // Line 1: code, no continuation
  // Line 2: '+' in col 5 → continuation of line 1
  std::string src = fmtLine("X = 1 +") + "     +2\n";
  auto toks = lex.tokenize(src);
  // All tokens from both physical lines share llno=0
  ASSERT_GE(toks.size(), 6u);
  for (std::size_t i = 0; i < toks.size() - 1; i++) {
    if (toks[i].type == TT::NEWLINE) continue;
    EXPECT_EQ(toks[i].llno, 0) << "token " << i << " has wrong llno";
  }
  // Physical line numbers differ: X is on lno=0, INT_LITERAL("2") on lno=1
  EXPECT_EQ(toks[0].lno, 0);
  bool found_2 = false;
  for (auto& t : toks) {
    if (t.type == TT::INT_LITERAL && t.value == "2") {
      EXPECT_EQ(t.lno, 1);
      EXPECT_EQ(t.llno, 0);
      found_2 = true;
    }
  }
  EXPECT_TRUE(found_2);
}

TEST_F(LexerTest, MultipleStatementsLlnoIncrements) {
  Lexer lex(cfg);
  // Two separate lines → llno increments after each statement
  std::string src = fmtLine("X = 1") + fmtLine("Y = 2");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 8u);
  EXPECT_EQ(toks[0].llno, 0); // X
  bool found_y = false;
  for (auto& t : toks) {
    if (t.type == TT::IDENTIFIER && t.value == "Y") {
      EXPECT_EQ(t.llno, 1);
      found_y = true;
    }
  }
  EXPECT_TRUE(found_y);
}

TEST_F(LexerTest, LabelOnNonContinuationOnly) {
  Lexer lex(cfg);
  // a continuation line has a blank label field (gfortran: Bad
  // continuation line); only the initial line's label is a LABEL
  std::string src = fmtLabel("10", "X =") + "     +2\n";
  auto toks = lex.tokenize(src);
  int label_count = 0;
  for (auto& t : toks)
    if (t.type == TT::LABEL) label_count++;
  EXPECT_EQ(label_count, 1);
  EXPECT_EQ(toks[0].type, TT::LABEL);
  EXPECT_EQ(toks[0].value, "10");
  EXPECT_THROW(lex.tokenize(fmtLabel("10", "X =") + "99999+2\n"),
               syntax_error);
}

TEST_F(LexerTest, IntLiteralDisambiguationFromDotOp) {
  Lexer lex(cfg);
  // "3.GT.0" → INT_LITERAL("3") GT INT_LITERAL("0"), not RL_LITERAL
  std::string src = fmtLine("3.GT.0");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[0].type, TT::INT_LITERAL);
  EXPECT_EQ(toks[0].value, "3");
  EXPECT_EQ(toks[1].type, TT::GT);
  EXPECT_EQ(toks[2].type, TT::INT_LITERAL);
  EXPECT_EQ(toks[2].value, "0");
}

TEST_F(LexerTest, RealLiteralLeadingDot) {
  Lexer lex(cfg);
  // ".5" → RL_LITERAL
  std::string src = fmtLine("X = .5");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::RL_LITERAL);
  EXPECT_EQ(toks[2].value, ".5");
}

TEST_F(LexerTest, DoubleLiteralLowercaseD) {
  Lexer lex(cfg);
  std::string src = fmtLine("X = 1.5d-3");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::DBL_LITERAL);
  EXPECT_EQ(toks[2].value, "1.5d-3");
}

TEST_F(LexerTest, RealLiteralEExponent) {
  Lexer lex(cfg);
  std::string src = fmtLine("X = 2.5E+4");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::RL_LITERAL);
  EXPECT_EQ(toks[2].value, "2.5E+4");
}

TEST_F(LexerTest, ComplexLiteralSignedComponents) {
  Lexer lex(cfg);
  // "(-1.0, +2.5D3)" → single CMPX_LITERAL
  std::string src = fmtLine("X = (-1.0, +2.5D3)");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::CMPX_LITERAL);
  EXPECT_EQ(toks[2].value, "(-1.0,+2.5D3)");
}

TEST_F(LexerTest, ComplexConstantWithExponentAfterPoint) {
  for (const char* text : {"(1.D0,2.D0)", "(1.E-3,-2.)", "(1.d+2,1)"}) {
    Lexer lex(cfg);
    std::string src = fmtLine("Z=" + std::string(text));
    auto toks = lex.tokenize(src);
    ASSERT_GE(toks.size(), 3u) << text;
    EXPECT_EQ(toks[2].value, text);
  }
  Lexer lex(cfg);
  std::string src = fmtLine("L=(1.EQ.2)");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 7u);
  EXPECT_EQ(toks[3].value, "1");
  EXPECT_EQ(toks[4].value, ".EQ.");
}

TEST_F(LexerTest, ParenExprNotComplexLiteral) {
  Lexer lex(cfg);
  // "(X + Y)" → LPAREN, not CMPX_LITERAL, because X is not a number
  std::string src = fmtLine("(X + Y)");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 1u);
  EXPECT_EQ(toks[0].type, TT::LPAREN);
}

TEST_F(LexerTest, ChrLiteralDoubleQuote) {
  Lexer lex(cfg);
  // Double-quoted string
  std::string src = fmtLine("X = \"WORLD\"");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::CHR_LITERAL);
  EXPECT_EQ(toks[2].value, "\"WORLD\"");
}

TEST_F(LexerTest, ChrLiteralEscapedQuote) {
  Lexer lex(cfg);
  // Doubled single quote inside string: 'IT''S' → CHR_LITERAL with escaped quote
  std::string src = fmtLine("X = 'IT''S'");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::CHR_LITERAL);
  EXPECT_EQ(toks[2].value, "'IT''S'");
}

TEST_F(LexerTest, EmptySourceEOF) {
  Lexer lex(cfg);
  std::string src;
  auto toks = lex.tokenize(src);
  lex.append_eof(toks);
  ASSERT_EQ(toks.size(), 1u);
  EXPECT_EQ(toks[0].type, TT::END_OF_FILE);
}

TEST_F(LexerTest, StartLnoOffsets) {
  Lexer lex(cfg);
  std::string src = fmtLine("X");
  auto toks = lex.tokenize(src, 5);
  // lno and llno of first token should be 5
  ASSERT_GE(toks.size(), 1u);
  EXPECT_EQ(toks[0].lno, 5);
  EXPECT_EQ(toks[0].llno, 5);
}

// ============================================================
// Helpers for bug-fix tests
// ============================================================

static std::vector<TT> types(const std::vector<Token>& toks) {
  std::vector<TT> out;
  for (const Token& t : toks) out.push_back(t.type);
  return out;
}

static bool hasType(const std::vector<Token>& toks, TT type) {
  for (const Token& t : toks)
    if (t.type == type) return true;
  return false;
}

// ============================================================
// Bug: lexer-complex-literal-ambiguity
// ============================================================

TEST_F(LexerTest, ComplexNotAfterIdentifierFunctionCall) {
  Lexer lex(cfg);
  std::string src = fmtLine("X = F(1, 2)");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::IDENTIFIER, TT::EQUALS, TT::IDENTIFIER, TT::LPAREN, TT::INT_LITERAL,
      TT::COMMA, TT::INT_LITERAL, TT::RPAREN, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
}

TEST_F(LexerTest, ComplexNotInCallArguments) {
  Lexer lex(cfg);
  std::string src = fmtLine("CALL S(1.0, 2.0)");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::CALL, TT::IDENTIFIER, TT::LPAREN, TT::RL_LITERAL, TT::COMMA,
      TT::RL_LITERAL, TT::RPAREN, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
}

TEST_F(LexerTest, ComplexNotAfterKeywordControlList) {
  Lexer lex(cfg);
  std::string src = fmtLine("WRITE (6, 100) X");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::WRITE, TT::LPAREN, TT::INT_LITERAL, TT::COMMA, TT::INT_LITERAL,
      TT::RPAREN, TT::IDENTIFIER, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
}

TEST_F(LexerTest, ComplexNotInComputedGoto) {
  Lexer lex(cfg);
  std::string src = fmtLine("GO TO (10, 20) I");
  auto toks = lex.tokenize(src);
  EXPECT_FALSE(hasType(toks, TT::CMPX_LITERAL));
  ASSERT_GE(toks.size(), 2u);
  EXPECT_EQ(toks[0].type, TT::GOTO);
  EXPECT_EQ(toks[1].type, TT::LPAREN);
}

TEST_F(LexerTest, ComplexNotInArrayDeclarator) {
  Lexer lex(cfg);
  std::string src = fmtLine("DIMENSION A(1, 2)");
  auto toks = lex.tokenize(src);
  EXPECT_FALSE(hasType(toks, TT::CMPX_LITERAL));
}

TEST_F(LexerTest, ComplexAfterEquals) {
  Lexer lex(cfg);
  std::string src = fmtLine("X = (1.0, 2.0)");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::CMPX_LITERAL);
  EXPECT_EQ(toks[2].value, "(1.0,2.0)");
}

TEST_F(LexerTest, ComplexInsideCallParens) {
  Lexer lex(cfg);
  std::string src = fmtLine("CALL S((1.0, -2.0))");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::CALL, TT::IDENTIFIER, TT::LPAREN, TT::CMPX_LITERAL, TT::RPAREN,
      TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[3].value, "(1.0,-2.0)");
}

TEST_F(LexerTest, ComplexAfterCommaInPrint) {
  Lexer lex(cfg);
  std::string src = fmtLine("PRINT *, (1.0, 2.0)");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 4u);
  EXPECT_EQ(toks[3].type, TT::CMPX_LITERAL);
}

TEST_F(LexerTest, ComplexAfterControlListRparen) {
  Lexer lex(cfg);
  std::string src = fmtLine("WRITE (*,*) (1.0, 2.0)");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 7u);
  EXPECT_EQ(toks[5].type, TT::RPAREN);
  EXPECT_EQ(toks[6].type, TT::CMPX_LITERAL);
}

TEST_F(LexerTest, ComplexAfterSlashInData) {
  Lexer lex(cfg);
  std::string src = fmtLine("DATA C /(1.0, 2.0)/");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 5u);
  EXPECT_EQ(toks[3].type, TT::CMPX_LITERAL);
  EXPECT_EQ(toks[4].type, TT::SLASH);
}

TEST_F(LexerTest, ComplexAfterOperator) {
  Lexer lex(cfg);
  std::string src = fmtLine("Y = X * (1.0, 2.0)");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 5u);
  EXPECT_EQ(toks[4].type, TT::CMPX_LITERAL);
}

TEST_F(LexerTest, ComplexAfterRelationalOperator) {
  Lexer lex(cfg);
  std::string src = fmtLine("IF (X .EQ. (1.0, 2.0)) Y = 1");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 5u);
  EXPECT_EQ(toks[4].type, TT::CMPX_LITERAL);
}

TEST_F(LexerTest, ComplexNotAtStatementStart) {
  Lexer lex(cfg);
  std::string src = fmtLine("(1.0, 2.0)");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 1u);
  EXPECT_EQ(toks[0].type, TT::LPAREN);
}

// ============================================================
// Bug: lexer-tab-format
// ============================================================

TEST_F(LexerTest, TabFormatLineNotDropped) {
  Lexer lex(cfg);
  std::string src = "\tX = 1\n";
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::IDENTIFIER, TT::EQUALS, TT::INT_LITERAL, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[0].value, "X");
}

TEST_F(LexerTest, TabFormatLabel) {
  Lexer lex(cfg);
  std::string src = "10\tX = 1\n";
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 2u);
  EXPECT_EQ(toks[0].type, TT::LABEL);
  EXPECT_EQ(toks[0].value, "10");
  EXPECT_EQ(toks[1].type, TT::IDENTIFIER);
}

TEST_F(LexerTest, TabFormatContinuation) {
  Lexer lex(cfg);
  std::string src = "\tX = 1 +\n\t1 2\n";
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::IDENTIFIER, TT::EQUALS, TT::INT_LITERAL, TT::PLUS, TT::INT_LITERAL,
      TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[4].value, "2");
  EXPECT_EQ(toks[4].lno, 1);
  EXPECT_EQ(toks[4].llno, 0);
  EXPECT_EQ(lex.count_logical_lines(src), 1);
}

TEST_F(LexerTest, TabFormatMixedWithFixedForm) {
  Lexer lex(cfg);
  std::string src = "\tX = 1\n" + fmtLine("Y = 2") + fmtLabel("100", "Z = 3");
  auto toks = lex.tokenize(src);
  int newlines = 0;
  for (const Token& t : toks)
    if (t.type == TT::NEWLINE) newlines++;
  EXPECT_EQ(newlines, 3);
  EXPECT_EQ(lex.count_logical_lines(src), 3);
  ASSERT_GE(toks.size(), 9u);
  EXPECT_EQ(toks[0].value, "X");
  EXPECT_EQ(toks[4].value, "Y");
  EXPECT_EQ(toks[8].type, TT::LABEL);
  EXPECT_EQ(toks[8].value, "100");
}

TEST_F(LexerTest, TabFormatCodeNotLimitedByMaxCol) {
  Lexer lex(cfg);
  // code field of a tab-format line may extend past column 72
  std::string src = "\tX = " + std::string(80, ' ') + "1\n";
  std::vector<Token> toks;
  EXPECT_NO_THROW(toks = lex.tokenize(src));
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::INT_LITERAL);
}

TEST_F(LexerTest, TabFormatInlineComment) {
  Lexer lex(cfg);
  std::string src = "10\tX = 'A!B' ! c\n";
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::LABEL, TT::IDENTIFIER, TT::EQUALS, TT::CHR_LITERAL, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[3].value, "'A!B'");
}

// ============================================================
// Bug: lexer-missing-keywords
// ============================================================

TEST_F(LexerTest, KeywordAssignStatement) {
  Lexer lex(cfg);
  std::string src = fmtLine("ASSIGN 10 TO I");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::ASSIGN, TT::INT_LITERAL, TT::TO, TT::IDENTIFIER, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
}

TEST_F(LexerTest, KeywordInquire) {
  Lexer lex(cfg);
  std::string src = fmtLine("INQUIRE (UNIT=6)");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 1u);
  EXPECT_EQ(toks[0].type, TT::INQUIRE);
}

TEST_F(LexerTest, KeywordDoWhile) {
  Lexer lex(cfg);
  std::string src = fmtLine("DO WHILE (X .LT. 1)");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 2u);
  EXPECT_EQ(toks[0].type, TT::DO);
  EXPECT_EQ(toks[1].type, TT::WHILE);
}

TEST_F(LexerTest, KeywordPrecisionAlone) {
  Lexer lex(cfg);
  std::string src = fmtLine("PRECISION");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 1u);
  EXPECT_EQ(toks[0].type, TT::PRECISION);
}

// ============================================================
// Bug: lexer-compound-keywords
// ============================================================

TEST_F(LexerTest, CompoundGoTo) {
  Lexer lex(cfg);
  std::string src = fmtLine("GO TO 10");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {TT::GOTO, TT::INT_LITERAL, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[0].value, "GOTO"); // blanks removed (ADR-043)
}

TEST_F(LexerTest, CompoundGoToManyBlanks) {
  Lexer lex(cfg);
  std::string src = fmtLine("go   to 10");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 1u);
  EXPECT_EQ(toks[0].type, TT::GOTO);
  EXPECT_EQ(toks[0].value, "goto");
}

TEST_F(LexerTest, CompoundGoToAcrossContinuation) {
  Lexer lex(cfg);
  std::string src = fmtLine("GO") + "     $TO 10\n";
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {TT::GOTO, TT::INT_LITERAL, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  // the words joined across the continuation line (ADR-043)
  EXPECT_EQ(toks[0].value, "GOTO");
}

TEST_F(LexerTest, SingleWordGotoStillWorks) {
  Lexer lex(cfg);
  std::string src = fmtLine("GOTO 10");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 1u);
  EXPECT_EQ(toks[0].type, TT::GOTO);
  EXPECT_EQ(toks[0].value, "GOTO");
}

TEST_F(LexerTest, GoAloneIsIdentifier) {
  Lexer lex(cfg);
  std::string src = fmtLine("GO = 1");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 1u);
  EXPECT_EQ(toks[0].type, TT::IDENTIFIER);
  EXPECT_EQ(toks[0].value, "GO");
}

TEST_F(LexerTest, CompoundEndIf) {
  Lexer lex(cfg);
  std::string src = fmtLine("END IF");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {TT::ENDIF, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[0].value, "ENDIF");
}

TEST_F(LexerTest, CompoundElseIf) {
  Lexer lex(cfg);
  std::string src = fmtLine("ELSE IF (X) THEN");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 2u);
  EXPECT_EQ(toks[0].type, TT::ELSEIF);
  EXPECT_EQ(toks[0].value, "ELSEIF");
  EXPECT_EQ(toks[1].type, TT::LPAREN);
}

TEST_F(LexerTest, CompoundEndDo) {
  Lexer lex(cfg);
  std::string src = fmtLine("END DO");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {TT::ENDDO, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
}

TEST_F(LexerTest, CompoundEndFile) {
  Lexer lex(cfg);
  std::string src = fmtLine("END FILE 6");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {TT::ENDFILE, TT::INT_LITERAL, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[0].value, "ENDFILE");
}

TEST_F(LexerTest, CompoundDoublePrecision) {
  Lexer lex(cfg);
  std::string src = fmtLine("DOUBLE PRECISION X");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {TT::DBLPREC, TT::IDENTIFIER, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[0].value, "DOUBLEPRECISION");
}

TEST_F(LexerTest, SingleWordDoublePrecision) {
  Lexer lex(cfg);
  std::string src = fmtLine("DOUBLEPRECISION X");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 1u);
  EXPECT_EQ(toks[0].type, TT::DBLPREC);
}

TEST_F(LexerTest, DoubleComplexNotMerged) {
  Lexer lex(cfg);
  std::string src = fmtLine("DOUBLE COMPLEX Z");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 2u);
  EXPECT_EQ(toks[0].type, TT::DOUBLE);
  EXPECT_EQ(toks[1].type, TT::COMPLEX);
}

TEST_F(LexerTest, CompoundBlockData) {
  Lexer lex(cfg);
  std::string src = fmtLine("BLOCK DATA FOO");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {TT::BLOCKDATA, TT::IDENTIFIER, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[0].value, "BLOCKDATA");
}

TEST_F(LexerTest, SingleWordBlockData) {
  Lexer lex(cfg);
  std::string src = fmtLine("BLOCKDATA FOO");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 1u);
  EXPECT_EQ(toks[0].type, TT::BLOCKDATA);
}

TEST_F(LexerTest, SingleWordEndForms) {
  Lexer lex(cfg);
  EXPECT_EQ(lex.tokenize(fmtLine("ENDIF"))[0].type, TT::ENDIF);
  EXPECT_EQ(lex.tokenize(fmtLine("ELSEIF (X) THEN"))[0].type, TT::ELSEIF);
  EXPECT_EQ(lex.tokenize(fmtLine("ENDDO"))[0].type, TT::ENDDO);
  EXPECT_EQ(lex.tokenize(fmtLine("ENDFILE 6"))[0].type, TT::ENDFILE);
}

TEST_F(LexerTest, EndAloneNotMergedAcrossStatements) {
  Lexer lex(cfg);
  std::string src = fmtLine("END") + fmtLine("IF (X) Y = 1");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[0].type, TT::END);
  EXPECT_EQ(toks[1].type, TT::NEWLINE);
  EXPECT_EQ(toks[2].type, TT::IF);
}

// ============================================================
// Bug: lexer-format-raw
// ============================================================

TEST_F(LexerTest, FormatSpecRaw) {
  Lexer lex(cfg);
  std::string src =
      fmtLabel("100", "FORMAT (I5, F10.2, 3(1X,E12.4), 'TXT', 2HAB, /)");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::LABEL, TT::FORMAT, TT::FORMAT_SPEC, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[2].value, "(I5, F10.2, 3(1X,E12.4), 'TXT', 2HAB, /)");
}

TEST_F(LexerTest, FormatSpecParensInQuotesAndHollerith) {
  Lexer lex(cfg);
  std::string src = fmtLabel("10", "FORMAT('(!)', 1H), A) ! comment");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::LABEL, TT::FORMAT, TT::FORMAT_SPEC, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[2].value, "('(!)', 1H), A)");
}

TEST_F(LexerTest, FormatSpecAcrossContinuation) {
  Lexer lex(cfg);
  std::string src = fmtLabel("100", "FORMAT (I5,") + "     $F10.2)\n";
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::LABEL, TT::FORMAT, TT::FORMAT_SPEC, TT::FORMAT_SPEC, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[2].value, "(I5,");
  EXPECT_EQ(toks[3].value, "F10.2)");
  EXPECT_EQ(toks[3].lno, 1);
  EXPECT_EQ(toks[3].llno, 0);
}

TEST_F(LexerTest, FormatSpecUnbalancedThrows) {
  Lexer lex(cfg);
  EXPECT_THROW(lex.tokenize(fmtLabel("100", "FORMAT (I5")), syntax_error);
  EXPECT_THROW(lex.tokenize(fmtLabel("100", "FORMAT (I5))")), syntax_error);
}

TEST_F(LexerTest, FormatSpecParenOnContinuationLine) {
  Lexer lex(cfg);
  std::string src = fmtLabel("100", "FORMAT") + "     $(I5, F10.2)\n";
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::LABEL, TT::FORMAT, TT::FORMAT_SPEC, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[2].value, "(I5, F10.2)");
  EXPECT_EQ(toks[2].lno, 1);
}

TEST_F(LexerTest, FormatSpecTrailingTextThrows) {
  Lexer lex(cfg);
  std::string src = fmtLabel("100", "FORMAT (I5) X");
  EXPECT_THROW(lex.tokenize(src), syntax_error);
}

TEST_F(LexerTest, FormatNotAtStatementStartIsGeneric) {
  Lexer lex(cfg);
  // FORMAT used as an I/O keyword-like word later in a statement
  std::string src = fmtLine("X = FORMAT(1)");
  auto toks = lex.tokenize(src);
  EXPECT_FALSE(hasType(toks, TT::FORMAT_SPEC));
}

// ============================================================
// Bug: lexer-hollerith
// ============================================================

TEST_F(LexerTest, HollerithAssignment) {
  Lexer lex(cfg);
  std::string src = fmtLine("C = 5HHELLO");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::IDENTIFIER, TT::EQUALS, TT::HOLLERITH, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[2].value, "5HHELLO");
}

TEST_F(LexerTest, HollerithWithBlankInData) {
  Lexer lex(cfg);
  std::string src = fmtLine("DATA X /4HAB C/");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 5u);
  EXPECT_EQ(toks[3].type, TT::HOLLERITH);
  EXPECT_EQ(toks[3].value, "4HAB C");
  EXPECT_EQ(toks[4].type, TT::SLASH);
}

TEST_F(LexerTest, HollerithSpecialCharsVerbatim) {
  Lexer lex(cfg);
  // '!' inside Hollerith text is not an inline comment
  std::string src = fmtLine("CALL S(3H!'()");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::CALL, TT::IDENTIFIER, TT::LPAREN, TT::HOLLERITH, TT::RPAREN,
      TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[3].value, "3H!'(");
}

TEST_F(LexerTest, HollerithFollowedByArgument) {
  Lexer lex(cfg);
  std::string src = fmtLine("CALL S(2HAB, 1)");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 6u);
  EXPECT_EQ(toks[3].type, TT::HOLLERITH);
  EXPECT_EQ(toks[3].value, "2HAB");
  EXPECT_EQ(toks[4].type, TT::COMMA);
  EXPECT_EQ(toks[5].type, TT::INT_LITERAL);
}

TEST_F(LexerTest, HollerithLowercase) {
  Lexer lex(cfg);
  std::string src = fmtLine("C = 5hhello");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::HOLLERITH);
  EXPECT_EQ(toks[2].value, "5hhello");
}

TEST_F(LexerTest, HollerithNotInsideIdentifier) {
  Lexer lex(cfg);
  std::string src = fmtLine("X5H = 1");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 1u);
  EXPECT_EQ(toks[0].type, TT::IDENTIFIER);
  EXPECT_EQ(toks[0].value, "X5H");
  EXPECT_FALSE(hasType(toks, TT::HOLLERITH));
}

TEST_F(LexerTest, HollerithNotAfterReal) {
  Lexer lex(cfg);
  std::string src = fmtLine("X = 1.5");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::RL_LITERAL);
  EXPECT_FALSE(hasType(lex.tokenize(fmtLine("X = 1.5H")), TT::HOLLERITH));
}

// a short line is padded with blanks to column 72 (gfortran, ADR-039)
TEST_F(LexerTest, HollerithPaddedToMaxCol) {
  Lexer lex(cfg);
  std::string src = fmtLine("C = 9HAB");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::HOLLERITH);
  EXPECT_EQ(toks[2].value, "9HAB       ");
}

TEST_F(LexerTest, HollerithPastStatementThrows) {
  Lexer lex(cfg);
  EXPECT_THROW(lex.tokenize(fmtLine("C = 80HAB")), syntax_error);
}

TEST_F(LexerTest, HollerithZeroCountThrows) {
  Lexer lex(cfg);
  std::string src = fmtLine("C = 0HABC");
  EXPECT_THROW(lex.tokenize(src), syntax_error);
}

TEST_F(LexerTest, HollerithCountsUtf8Codepoints) {
  cfg.codepoint = Codepoint::UTF8;
  Lexer lex(cfg);
  // 2 codepoints, 4 bytes
  std::string src = fmtLine("C = 2H\xC3\xA9\xC3\xA8");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 3u);
  EXPECT_EQ(toks[2].type, TT::HOLLERITH);
  EXPECT_EQ(toks[2].value, "2H\xC3\xA9\xC3\xA8");
}

// ============================================================
// Bug: lexer-error-cases
// ============================================================

TEST_F(LexerTest, UnterminatedStringThrows) {
  Lexer lex(cfg);
  EXPECT_THROW(lex.tokenize(fmtLine("X = 'unterminated")), syntax_error);
  EXPECT_THROW(lex.tokenize(fmtLine("X = \"open")), syntax_error);
}

TEST_F(LexerTest, MalformedExponentThrows) {
  Lexer lex(cfg);
  EXPECT_THROW(lex.tokenize(fmtLine("X = 1.0E")), syntax_error);
  EXPECT_THROW(lex.tokenize(fmtLine("X = 1.0E+")), syntax_error);
  EXPECT_THROW(lex.tokenize(fmtLine("X = 2.D")), syntax_error);
  EXPECT_THROW(lex.tokenize(fmtLine("X = .5E")), syntax_error);
}

TEST_F(LexerTest, DotOperatorAfterIntegerWinsOverExponent) {
  Lexer lex(cfg);
  std::string src = fmtLine("IF (1.EQ.2) X = 3.EQ.Y");
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::IF, TT::LPAREN, TT::INT_LITERAL, TT::EQ, TT::INT_LITERAL,
      TT::RPAREN, TT::IDENTIFIER, TT::EQUALS, TT::INT_LITERAL, TT::EQ,
      TT::IDENTIFIER, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
}

TEST_F(LexerTest, ValidExponentsStillLex) {
  Lexer lex(cfg);
  std::string src_a = fmtLine("X = 1.E5");
  auto a = lex.tokenize(src_a);
  ASSERT_GE(a.size(), 3u);
  EXPECT_EQ(a[2].type, TT::RL_LITERAL);
  EXPECT_EQ(a[2].value, "1.E5");
  std::string src_b = fmtLine("X = 1.5D0");
  auto b = lex.tokenize(src_b);
  ASSERT_GE(b.size(), 3u);
  EXPECT_EQ(b[2].type, TT::DBL_LITERAL);
  EXPECT_EQ(b[2].value, "1.5D0");
  std::string src_c = fmtLine("L = X.EQ.1.0");
  auto c = lex.tokenize(src_c);
  ASSERT_GE(c.size(), 5u);
  EXPECT_EQ(c[3].type, TT::EQ);
  EXPECT_EQ(c[4].type, TT::RL_LITERAL);
  EXPECT_EQ(c[4].value, "1.0");
}

// A kind suffix (1_8, 1.0_K, .TRUE._4) is part of the constant; blanks do
// not count, and _ in a name or after a type's length is no suffix.
TEST_F(LexerTest, KindSuffixesOfConstants) {
  Lexer lex(cfg);
  struct Case { const char* stmt; std::size_t at; TT type; const char* value; };
  const Case cases[] = {
    {"X = 1_8", 2, TT::INT_LITERAL, "1_8"},
    {"X = 1_K8 + 2", 2, TT::INT_LITERAL, "1_K8"},
    {"X = 1. 0 _ 8", 2, TT::RL_LITERAL, "1.0_8"},
    {"X = 1._8", 2, TT::RL_LITERAL, "1._8"},
    {"X = .5E1_4", 2, TT::RL_LITERAL, ".5E1_4"},
    {"L = .TRUE._4", 2, TT::TRUE, ".TRUE._4"},
    {"Z = (1.0_8,2)", 2, TT::CMPX_LITERAL, "(1.0_8,2)"},
    {"C = 1_'A'", 2, TT::INT_LITERAL, "1_"},
    {"C = 1_'A'", 3, TT::CHR_LITERAL, "'A'"},
    {"X_8 = 1", 0, TT::IDENTIFIER, "X_8"},
    {"INTEGER*4_8 C", 2, TT::INT_LITERAL, "4"},
  };
  for (const Case& c : cases) {
    std::string src = fmtLine(c.stmt);
    auto tokens = lex.tokenize(src);
    ASSERT_GT(tokens.size(), c.at) << c.stmt;
    EXPECT_EQ(tokens[c.at].type, c.type) << c.stmt;
    EXPECT_EQ(tokens[c.at].value, c.value) << c.stmt;
  }
}

// ============================================================
// Bug: lexer-line-numbers (1-based like the parser, ADR-013)
// ============================================================

static std::string lex_error(Lexer& lex, const std::string& src,
                             int start_lno = 0) {
  try {
    lex.tokenize(src, start_lno);
  } catch (const std::exception& e) {
    return e.what();
  }
  return "";
}

TEST_F(LexerTest, ErrorLinesAreOneBased) {
  Lexer lex(cfg);
  EXPECT_EQ(lex_error(lex, fmtLine("X = 'abc")),
            "line 1: unterminated character constant");
  EXPECT_EQ(lex_error(lex, "C comment\n" + fmtLine("I = 1") +
                           fmtLine("X = 1.0E")),
            "line 3: malformed exponent in '1.0E'");
  EXPECT_EQ(lex_error(lex, fmtLine("I = 1") + fmtLine(std::string(67, 'X'))),
            "line 2: exceeds maximum column 72");
  EXPECT_EQ(lex_error(lex, fmtLine("I = 1") + fmtLabel("10", "FORMAT (I5")),
            "line 2: unbalanced parentheses in FORMAT specification");
  EXPECT_EQ(lex_error(lex, fmtLabel("10", "FORMAT (I5) X")),
            "line 1: unexpected text after FORMAT specification");
  EXPECT_EQ(lex_error(lex, fmtLine("C = 0HABC")),
            "line 1: invalid Hollerith constant '0HABC'");
  // start_lno (REPL blocks) offsets the 0-based physical line
  EXPECT_EQ(lex_error(lex, fmtLine("X = 'abc"), 4),
            "line 5: unterminated character constant");
}

// ============================================================
// Bug: lexer-crlf (ADR-040)
// ============================================================

TEST_F(LexerTest, CrlfLineEndings) {
  Lexer lex(cfg);
  std::string lf = "C comment\n" + fmtLabel("10", "X = 'A'") +
                   "     $  + 1\n" + fmtLine("END");
  std::string crlf;
  for (char c : lf) {
    if (c == '\n') crlf += '\r';
    crlf += c;
  }
  auto a = lex.tokenize(lf);
  auto b = lex.tokenize(crlf);
  EXPECT_EQ(types(a), types(b));
  ASSERT_EQ(a.size(), b.size());
  for (std::size_t i = 0; i < a.size(); ++i)
    EXPECT_EQ(a[i].value, b[i].value) << i;
  // the CR does not count as column 73
  std::string full = "      " + std::string(66, 'X') + "\r\n";
  EXPECT_NO_THROW(lex.tokenize(full));
  EXPECT_EQ(lex.count_logical_lines(crlf), lex.count_logical_lines(lf));
}

// ============================================================
// Bug: lexer-continued-literals (ADR-039)
// ============================================================

TEST_F(LexerTest, ContinuedCharConstantPaddedToMaxCol) {
  Lexer lex(cfg);
  // quote in column 11, text to column 72, DEF] from column 7: gfortran
  // puts D at position 62 of the constant
  std::string src = fmtLine("C = '[ABC") + "     $DEF]', Y\n";
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::IDENTIFIER, TT::EQUALS, TT::CHR_LITERAL, TT::COMMA,
      TT::IDENTIFIER, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[2].value, "'[ABC" + std::string(57, ' ') + "DEF]'");
  EXPECT_EQ(toks[2].value.find('D'), 62u);
  EXPECT_EQ(toks[2].lno, 0);
  EXPECT_EQ(toks[3].lno, 1);
  // the text outlives a copy of the tokens as long as the lexer's texts
  // (the constant, then the statement's squeezed code, ADR-043)
  std::list<std::string> texts = lex.take_texts();
  ASSERT_EQ(texts.size(), 2u);
  EXPECT_EQ(texts.front().data(), toks[2].value.data());
}

TEST_F(LexerTest, ContinuedCharConstantOverManyLines) {
  Lexer lex(cfg);
  // three lines, a comment and a blank line between; ! is text
  std::string src = fmtLine("C = '[A!") + "C note\n\n" + "     $B\n" +
                    "     $C]' ! comment\n";
  auto toks = lex.tokenize(src);
  ASSERT_EQ(toks.size(), 4u);
  EXPECT_EQ(toks[2].type, TT::CHR_LITERAL);
  EXPECT_EQ(toks[2].value, "'[A!" + std::string(58, ' ') + "B" +
                           std::string(65, ' ') + "C]'");
  // tab format: the code field counts from column 7 as well
  std::string tab = "\tC = '[ABC\n\t1DEF]'\n";
  auto t = lex.tokenize(tab);
  ASSERT_EQ(t.size(), 4u);
  EXPECT_EQ(t[2].value, "'[ABC" + std::string(57, ' ') + "DEF]'");
}

TEST_F(LexerTest, QuoteClosingAFullLine) {
  Lexer lex(cfg);
  // the closing quote in column 72 and a quote in column 7 of the next
  // line are a doubled quote (gfortran)
  std::string first = "      C = 'AB" + std::string(58, ' ') + "'\n";
  std::string doubled = first + "     $'CD'\n";
  auto toks = lex.tokenize(doubled);
  ASSERT_EQ(toks.size(), 4u);
  EXPECT_EQ(toks[2].value, "'AB" + std::string(58, ' ') + "''CD'");
  // anything else ends the constant at column 72
  std::string concat = first + "     $// 'X'\n";
  auto cat = lex.tokenize(concat);
  std::vector<TT> expect = {
      TT::IDENTIFIER, TT::EQUALS, TT::CHR_LITERAL, TT::DSLASH,
      TT::CHR_LITERAL, TT::NEWLINE};
  EXPECT_EQ(types(cat), expect);
  EXPECT_EQ(cat[2].value, "'AB" + std::string(58, ' ') + "'");
  auto alone = lex.tokenize(first);
  ASSERT_EQ(alone.size(), 4u);
  EXPECT_EQ(alone[2].type, TT::CHR_LITERAL);
}

TEST_F(LexerTest, ContinuedCharConstantNotContinuedThrows) {
  Lexer lex(cfg);
  EXPECT_EQ(lex_error(lex, fmtLine("I = 1") + fmtLine("C = 'ABC") +
                           fmtLine("END")),
            "line 2: unterminated character constant");
  EXPECT_EQ(lex_error(lex, fmtLine("C = 'ABC") + "     $DEF\n"),
            "line 1: unterminated character constant");
}

// gfortran: "Bad continuation line"; a blank line before it is a comment
TEST_F(LexerTest, ContinuationLineWithoutStatementThrows) {
  Lexer lex(cfg);
  EXPECT_EQ(lex_error(lex, "     +X = 1\n" + fmtLine("END")),
            "line 1: continuation line without a statement to continue");
  EXPECT_EQ(lex_error(lex, "C comment\n      \n     +X = 1\n"),
            "line 3: continuation line without a statement to continue");
  EXPECT_EQ(lex_error(lex, fmtLine("X = 1") + "C comment\n     ++ 2\n"),
            "");
  // a '!' in column 6 with no statement before it starts an initial line
  // with no code, which continuation lines continue (gfortran); so does a
  // '0' there; the first continuation line after the '!' one must not have
  // code in column 7 (gfortran: Bad continuation line)
  {
    Lexer first(cfg);
    auto values = [&](const std::string& src) {
      std::string out;
      for (const Token& t : first.tokenize(src))
        out += t.type == TT::NEWLINE ? std::string("|")
                                     : std::string(t.value) + " ";
      return out;
    };
    EXPECT_EQ(values("     ! c\n" + fmtLine("X = 1")), "|X = 1 |");
    EXPECT_EQ(values("     !\n"), "|");
    EXPECT_EQ(values("     ! c\n     + X = 1\n"), "X = 1 |");
    EXPECT_EQ(values("     0\n     + X = 1\n"), "X = 1 |");
    EXPECT_EQ(values("     0! c\n     +X = 1\n"), "X = 1 |");
    // the second '!' line continues the first with the code c
    EXPECT_EQ(values("     ! c\n     ! c\n" + fmtLine("X = 1")),
              "c |X = 1 |");
    EXPECT_EQ(lex_error(first, "     ! c\n     +X = 1\n"),
              "line 2: continuation line without a statement to continue");
    EXPECT_EQ(values("     ! c\n     +! x\n" + fmtLine("X = 1")),
              "|X = 1 |");
    // a TAB in column 7 is code there, also with nothing after it
    EXPECT_EQ(lex_error(first, "     !\n     +\tX=1\n"),
              "line 2: continuation line without a statement to continue");
    EXPECT_EQ(lex_error(first, "     !\n     +\t\n"),
              "line 2: continuation line without a statement to continue");
    EXPECT_EQ(lex_error(first, "     !\n\t1\tX=1\n"),
              "line 2: continuation line without a statement to continue");
    EXPECT_EQ(values("     !\n     + \tX=1\n"), "X = 1 |");
    EXPECT_EQ(values("     !\n     + \n     +\tX=1\n"), "X = 1 |");
    EXPECT_EQ(values("     0\n     +\tX=1\n"), "X = 1 |");
    // the rule holds across continuation lines whose column 7 is a '!'
    EXPECT_EQ(lex_error(first, "     ! c\n     +! x\n     +X=2\n"),
              "line 3: continuation line without a statement to continue");
    EXPECT_EQ(lex_error(first, "     ! c\n     !!x\n     +X=2\n"),
              "line 3: continuation line without a statement to continue");
    // and ends at one whose column 7 is blank
    EXPECT_EQ(values("     ! c\n     + ! x\n     +X=2\n"), "X = 2 |");
    EXPECT_EQ(first.count_logical_lines("     ! c\n" + fmtLine("X = 1")), 2);
    // its '!' comment, or the one filling an initial line's code field,
    // may run past column 72
    EXPECT_EQ(values("     !" + std::string(90, 'x') + "\n" +
                     fmtLine("X = 1")), "|X = 1 |");
    EXPECT_EQ(values("     0!" + std::string(90, 'x') + "\n" +
                     fmtLine("X = 1")), "|X = 1 |");
  }
  // a continuation line has no label (gfortran: Bad continuation line,
  // Statement label without statement), also before a tab-format TAB
  EXPECT_EQ(lex_error(lex, fmtLine("X = 1 +") + "1    + 2\n"),
            "line 2: continuation line with a label");
  EXPECT_EQ(lex_error(lex, fmtLine("X = 1 +") + "1\t1 2\n"),
            "line 2: continuation line with a label");
  EXPECT_EQ(lex_error(lex, "1    ! c\n" + fmtLine("X = 1")),
            "line 1: continuation line with a label");
  // a line holding only a '!' comment is a comment line too: it neither
  // starts a statement nor ends the one a continuation line goes on with
  EXPECT_EQ(lex_error(lex, "      ! c\n     + X = 1\n"),
            "line 2: continuation line without a statement to continue");
  std::vector<Token> toks = lex.tokenize(fmtLine("X = 1 +") + "      ! c\n"
                                         "      \n     + 2\n");
  ASSERT_EQ(toks.size(), 6u);
  EXPECT_EQ(toks[4].value, "2");
  EXPECT_EQ(toks[5].type, TT::NEWLINE);
}

// A line of blanks and a '!' comment is a comment line wherever the '!'
// stands, except in column 6, where it marks a continuation line (gfortran)
TEST_F(LexerTest, BangCommentLinesAreCommentLines) {
  auto values = [&](const std::string& src) {
    Lexer lex(cfg);
    std::string out;
    for (const Token& t : lex.tokenize(src))
      out += t.type == TT::NEWLINE ? std::string("|")
                                   : std::string(t.value) + " ";
    return out;
  };
  // b1: '!' in column 4 after a statement
  EXPECT_EQ(values(fmtLine("X = 1") + "   ! comment\n" + fmtLine("END")),
            "X = 1 |END |");
  // b3: between a line and its continuation line
  EXPECT_EQ(values(fmtLine("X = 1 +") + "  !  comment\n     + 2\n"),
            "X = 1 + 2 |");
  // b4: in column 1 as the first line
  EXPECT_EQ(values("!comment\n" + fmtLine("X = 1")), "X = 1 |");
  // b6: in column 5 (not a label field)
  EXPECT_EQ(values("    ! comment\n" + fmtLine("X = 1")), "X = 1 |");
  // in column 6 it continues the line before
  EXPECT_EQ(values(fmtLine("X = 1") + "     !+ 2\n"), "X = 1 + 2 |");
  // but after a label-field TAB it is in the code field: a comment
  EXPECT_EQ(values(fmtLine("X = 1 +") + "\t    ! c\n     + 2\n"),
            "X = 1 + 2 |");
  EXPECT_EQ(values(fmtLine("X = 1 +") + "    \t! c\n     + 2\n"),
            "X = 1 + 2 |");
  // inside a constant continued across it: the constant pads to column 72
  // and goes on with the continuation line
  EXPECT_EQ(values(fmtLine("C = 'AB") + "   ! x\n     +CD'\n"),
            "C = 'AB" + std::string(59, ' ') + "CD' |");
  Lexer lex(cfg);
  std::string spec;
  for (const Token& t : lex.tokenize("   10 FORMAT ('AB\n   ! x\n"
                                     "     +CD')\n"))
    if (t.type == TT::FORMAT_SPEC) spec += t.value;
  EXPECT_EQ(spec, "('AB" + std::string(55, ' ') + "CD')");
}

// A form feed (a page break of old sources) is a blank: a line of blanks
// and form feeds is a comment line, also between a statement and its
// continuation and inside a continued constant; in the code field it
// separates nothing; in a constant it stays.  A vertical tab is not blank
// (gfortran -std=legacy).
TEST_F(LexerTest, FormFeedIsBlank) {
  Lexer lex(cfg);
  auto values = [&](const std::string& src) {
    std::string out;
    for (const Token& t : lex.tokenize(src))
      out += t.type == TT::NEWLINE ? std::string("|")
                                   : std::string(t.value) + " ";
    return out;
  };
  EXPECT_EQ(values(fmtLine("X = 1") + "\f\n" + fmtLine("END")),
            "X = 1 |END |");
  EXPECT_EQ(values("  \f\f\n" + fmtLine("X = 1")), "X = 1 |");
  EXPECT_EQ(values(fmtLine("X = 1 +") + "\f\n     + 2\n"), "X = 1 + 2 |");
  EXPECT_EQ(values(fmtLine("X = 1 \f+ 2")), "X = 1 + 2 |");
  EXPECT_EQ(values(fmtLine("C = 'A\fB'")), "C = 'A\fB' |");
  EXPECT_EQ(values(fmtLine("C = 'AB") + "\f\n     +CD'\n"),
            "C = 'AB" + std::string(59, ' ') + "CD' |");
  // a vertical tab line is a label field the parser rejects
  EXPECT_EQ(lex.tokenize("\v\n" + fmtLine("X = 1")).at(0).type, TT::LABEL);
}

TEST_F(LexerTest, ContinuedHollerith) {
  Lexer lex(cfg);
  // 5 characters, the padding to column 72, then 5 from the next line
  std::string code = "DATA C /60HABCDE";
  std::size_t pad = 66 - code.size();
  std::string src = fmtLine(code) + "     $FGHIJ/\n";
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {
      TT::DATA, TT::IDENTIFIER, TT::SLASH, TT::HOLLERITH, TT::SLASH,
      TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[3].value, "60HABCDE" + std::string(pad, ' ') + "FGHIJ");
  // ending inside the next line's padding
  std::string short_src = fmtLine("CALL S(70HAB") + "     $CD\n";
  auto end = lex.tokenize(short_src);
  ASSERT_EQ(end.size(), 5u);
  EXPECT_EQ(end[3].type, TT::HOLLERITH);
  EXPECT_EQ(end[3].value.size(), 73u);
  EXPECT_EQ(end[3].value.substr(0, 5), "70HAB");
  // count past the statement
  EXPECT_EQ(lex_error(lex, fmtLine("CALL S(200HAB") + "     $CD)\n"),
            "line 1: invalid Hollerith constant '200HAB'");
}

TEST_F(LexerTest, FormatTextAcrossContinuation) {
  Lexer lex(cfg);
  auto spec = [](const std::vector<Token>& toks) {
    std::string out;
    for (const Token& t : toks)
      if (t.type == TT::FORMAT_SPEC) out += t.value;
    return out;
  };
  std::string code = "  100 FORMAT (1X, '[ABCDE";
  std::string q_src = code + "\n     $FGHIJ]')\n";
  auto q = lex.tokenize(q_src);
  EXPECT_EQ(spec(q), "(1X, '[ABCDE" + std::string(72 - code.size(), ' ') +
                     "FGHIJ]')");
  EXPECT_EQ(q.back().type, TT::NEWLINE);
  // the kanban example: 10H takes ABCDE and 5 pad blanks, FGHIJ) is format
  // text (gfortran: Nonnegative width required)
  std::string h_src = fmtLabel("100", "FORMAT (10HABCDE") + "     $FGHIJ)\n";
  auto h = lex.tokenize(h_src);
  EXPECT_EQ(spec(h), "(10HABCDE     FGHIJ)");
  // a Hollerith spanning the line end; one ending in the padding
  std::string hcode = "  100 FORMAT (1X, 56HABCDE";
  std::string hl_src = hcode + "\n     $FGHIJ, '|')\n";
  auto hl = lex.tokenize(hl_src);
  EXPECT_EQ(spec(hl), "(1X, 56HABCDE" + std::string(72 - hcode.size(), ' ') +
                      "FGHIJ, '|')");
  std::string hp_src = fmtLabel("1", "FORMAT (1X, 5HAB") + "     $, 'X')\n";
  auto hp = lex.tokenize(hp_src);
  EXPECT_EQ(spec(hp), "(1X, 5HAB   , 'X')");
  EXPECT_EQ(lex_error(lex, fmtLabel("1", "FORMAT (1X, 'AB") +
                           fmtLine("END")),
            "line 1: unterminated character constant");
  EXPECT_EQ(lex_error(lex, fmtLabel("1", "FORMAT (200HAB") + "     $C)\n"),
            "line 1: invalid Hollerith constant '200HAB'");
}

// ============================================================
// Extension: lexer-hex-octal (BOZ constants, ADR-041)
// ============================================================

TEST_F(LexerTest, BozConstants) {
  Lexer lex(cfg);
  std::string src = fmtLine(
      "DATA I /Z'1F', z\"1f\", O'17', B'101', Z '1F', Z'1 F'/");
  auto toks = lex.tokenize(src);
  std::vector<std::string> values;
  for (const Token& t : toks)
    if (t.type == TT::BOZ_LITERAL) values.emplace_back(t.value);
  // the value is the letter and the quoted digits, blanks between them
  // dropped like other insignificant blanks (Z '1F' was kept as written
  // before lexer-blank-followups)
  std::vector<std::string> expect = {
      "Z'1F'", "z\"1f\"", "O'17'", "B'101'", "Z'1F'", "Z'1 F'"};
  EXPECT_EQ(values, expect);
}

TEST_F(LexerTest, BozErrors) {
  Lexer lex(cfg);
  EXPECT_EQ(lex_error(lex, fmtLine("DATA I /Z'1G'/")),
            "line 1: invalid digit 'G' in BOZ constant Z'1G'");
  EXPECT_EQ(lex_error(lex, fmtLine("DATA I /O'18'/")),
            "line 1: invalid digit '8' in BOZ constant O'18'");
  EXPECT_EQ(lex_error(lex, fmtLine("DATA I /B'102'/")),
            "line 1: invalid digit '2' in BOZ constant B'102'");
  EXPECT_EQ(lex_error(lex, fmtLine("DATA I /Z''/")),
            "line 1: BOZ constant Z'' has no digits");
  // rejected by gfortran -std=legacy
  EXPECT_EQ(lex_error(lex, fmtLine("DATA I /X'FF'/")),
            "line 1: hexadecimal constant X'FF' uses the nonstandard X "
            "instead of Z");
  EXPECT_EQ(lex_error(lex, fmtLine("DATA I /'1F'X/")),
            "line 1: BOZ constant '1F'X uses the nonstandard postfix form");
  EXPECT_EQ(lex_error(lex, fmtLine("DATA I /'17'o/")),
            "line 1: BOZ constant '17'o uses the nonstandard postfix form");
}

// parser-type-followups: gfortran -std=legacy reports the postfix form also
// with blanks or a line end between the constant and its letter (before:
// expected '/', found 'X'); a name after a constant is no BOZ letter.
TEST_F(LexerTest, PostfixBozAfterBlanksOrLineEnd) {
  Lexer lex(cfg);
  const char* postfix =
      "BOZ constant '1F'X uses the nonstandard postfix form";
  EXPECT_EQ(lex_error(lex, fmtLine("DATA I /'1F' X/")),
            std::string("line 1: ") + postfix);
  EXPECT_EQ(lex_error(lex, fmtLine("DATA I /'1F'") + "     $X/\n"),
            std::string("line 2: ") + postfix);
  EXPECT_EQ(lex_error(lex, fmtLine("DATA I /'1F'") + "     $  X /\n"),
            std::string("line 2: ") + postfix);
  EXPECT_EQ(lex_error(lex, fmtLine("DATA I /'1F' Z'1'/")),
            "line 1: BOZ constant '1F'Z uses the nonstandard postfix form");
  auto toks = lex.tokenize(fmtLine("DATA C /'1F'/ X /1/") +
                           fmtLine("C = 'A'") + "     $//X\n");
  EXPECT_FALSE(hasType(toks, TT::BOZ_LITERAL));
}

TEST_F(LexerTest, BozLettersStayNames) {
  Lexer lex(cfg);
  std::string src = fmtLine("Z = B(1) + O + X") + fmtLine("CALL B('A')") +
                    fmtLine("ZZ = 'A'//X") + fmtLine("C = 'AB'//Z");
  auto toks = lex.tokenize(src);
  EXPECT_FALSE(hasType(toks, TT::BOZ_LITERAL));
  EXPECT_EQ(toks[0].type, TT::IDENTIFIER);
  EXPECT_EQ(toks[2].type, TT::IDENTIFIER);
  EXPECT_EQ(toks[3].type, TT::LPAREN);
}

// ============================================================
// Bug: lexer-blank-policy (F77 3.1.6: blanks are insignificant, ADR-043)
// ============================================================

// The token values of src joined by '|', the statement ends dropped.
static std::string values(Lexer& lex, const std::string& src) {
  std::string out;
  for (const Token& t : lex.tokenize(src)) {
    if (t.type == TT::NEWLINE) continue;
    if (not out.empty()) out += '|';
    out += std::string(t.value);
  }
  return out;
}

TEST_F(LexerTest, BlanksDoNotSplitNamesOrNumbers) {
  Lexer lex(cfg);
  EXPECT_EQ(values(lex, fmtLine("I N T 9 = 1 000")), "INT9|=|1000");
  EXPECT_EQ(values(lex, fmtLine("X = 1.5 E 3 + 3. 14 + 1 0 . 5")),
            "X|=|1.5E3|+|3.14|+|10.5");
  EXPECT_EQ(values(lex, fmtLine("X = 1.0 D 0 + .5 E 2")),
            "X|=|1.0D0|+|.5E2");
  auto toks = lex.tokenize(fmtLine("X = 1.5 E 3 + 1 . 0 D 0"));
  EXPECT_EQ(toks[2].type, TT::RL_LITERAL);
  EXPECT_EQ(toks[4].type, TT::DBL_LITERAL);
  // operators: . EQ . is .EQ., * * is **, / / is //
  toks = lex.tokenize(
      fmtLine("L = X . EQ . 2 * * 3 . AND . C / / 'A' . N E ."));
  std::vector<TT> expect = {
      TT::IDENTIFIER, TT::EQUALS, TT::IDENTIFIER, TT::EQ, TT::INT_LITERAL,
      TT::DSTAR, TT::INT_LITERAL, TT::AND, TT::IDENTIFIER, TT::DSLASH,
      TT::CHR_LITERAL, TT::NE, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  // constants keep their blanks
  EXPECT_EQ(values(lex, fmtLine("C = 'A B' // 3HX Y")), "C|=|'A B'|//|3HX Y");
}

TEST_F(LexerTest, NamesJoinAcrossContinuationLines) {
  Lexer lex(cfg);
  // resource/subroutine_4.f and function_1.f: one name each
  std::string src = fmtLine("INTEGER*4 int8, int9") +
                    "     +          int10\n" + fmtLine("integer*4 a") +
                    "     .          b\n" + "     .          c\n";
  EXPECT_EQ(values(lex, src),
            "INTEGER|*|4|int8|,|int9int10|integer|*|4|abc");
  auto toks = lex.tokenize(src);
  EXPECT_EQ(toks[5].lno, 0); // a joined name is on its first line
  EXPECT_EQ(toks[5].llno, 0);
  EXPECT_EQ(toks[10].lno, 2);
  // numbers and keywords as well
  EXPECT_EQ(values(lex, fmtLine("GO") + "     $TO 1\n" + "     $0\n"),
            "GOTO|10");
}

TEST_F(LexerTest, KeywordsGluedToNamesAreSplit) {
  Lexer lex(cfg);
  EXPECT_EQ(values(lex, fmtLine("INTEGERX, Y")), "INTEGER|X|,|Y");
  EXPECT_EQ(values(lex, fmtLine("CALLSUB(1)")), "CALL|SUB|(|1|)");
  EXPECT_EQ(values(lex, fmtLine("GOTO10")), "GOTO|10");
  EXPECT_EQ(values(lex, fmtLine("G O T O 1 0")), "GOTO|10");
  EXPECT_EQ(values(lex, fmtLine("PRINT*,X")), "PRINT|*|,|X");
  EXPECT_EQ(values(lex, fmtLine("PRINT10,X")), "PRINT|10|,|X");
  EXPECT_EQ(values(lex, fmtLine("READ(5,*)X")), "READ|(|5|,|*|)|X");
  EXPECT_EQ(values(lex, fmtLine("GOTO(10,20)I")), "GOTO|(|10|,|20|)|I");
  EXPECT_EQ(values(lex, fmtLine("REWIND 10 20")), "REWIND|1020");
  EXPECT_EQ(values(lex, fmtLine("SUBROUTINESUB(I)")),
            "SUBROUTINE|SUB|(|I|)");
  EXPECT_EQ(values(lex, fmtLine("BLOCK DATA B D")), "BLOCKDATA|BD");
  EXPECT_EQ(values(lex, fmtLine("COMMON / B L K / X")), "COMMON|/|BLK|/|X");
  EXPECT_EQ(values(lex, fmtLine("IMPLICITREAL*8(A-H),DOUBLECOMPLEX(Z)")),
            "IMPLICIT|REAL|*|8|(|A|-|H|)|,|DOUBLE|COMPLEX|(|Z|)");
  EXPECT_EQ(values(lex, fmtLine("END INTERFACE G")), "END|INTERFACE|G");
  auto toks = lex.tokenize(fmtLine("ASSIGN10TOTOTAL"));
  std::vector<TT> expect = {TT::ASSIGN, TT::INT_LITERAL, TT::TO,
                            TT::IDENTIFIER, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[3].value, "TOTAL");
  // the statement of a logical IF, and IF THEN
  toks = lex.tokenize(fmtLine("IF(X)GOTO10") + fmtLine("IF(X)THEN") +
                      fmtLine("E L S E I F (X) T H E N") +
                      fmtLine("E N D I F"));
  expect = {TT::IF, TT::LPAREN, TT::IDENTIFIER, TT::RPAREN, TT::GOTO,
            TT::INT_LITERAL, TT::NEWLINE,
            TT::IF, TT::LPAREN, TT::IDENTIFIER, TT::RPAREN, TT::THEN,
            TT::NEWLINE,
            TT::ELSEIF, TT::LPAREN, TT::IDENTIFIER, TT::RPAREN, TT::THEN,
            TT::NEWLINE, TT::ENDIF, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  toks = lex.tokenize(fmtLine("D O U B L E P R E C I S I O N X") +
                      fmtLine("DOUBLE COMPLEX Z") + fmtLine("DOWHILE(L)") +
                      fmtLine("DO 10, WHILE (L)"));
  expect = {TT::DBLPREC, TT::IDENTIFIER, TT::NEWLINE,
            TT::DOUBLE, TT::COMPLEX, TT::IDENTIFIER, TT::NEWLINE,
            TT::DO, TT::WHILE, TT::LPAREN, TT::IDENTIFIER, TT::RPAREN,
            TT::NEWLINE,
            TT::DO, TT::INT_LITERAL, TT::COMMA, TT::WHILE, TT::LPAREN,
            TT::IDENTIFIER, TT::RPAREN, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
}

// An assignment keeps its target whole: DO 10 I = 1.10 assigns DO10I;
// with a ',' after the '=' it is a DO loop (F77 11.10.1, gfortran).
TEST_F(LexerTest, DoLoopOrAssignment) {
  Lexer lex(cfg);
  EXPECT_EQ(values(lex, fmtLine("DO 10 I = 1.10")), "DO10I|=|1.10");
  EXPECT_EQ(values(lex, fmtLine("DO 10 I = F(1, 2)")),
            "DO10I|=|F|(|1|,|2|)");
  EXPECT_EQ(values(lex, fmtLine("DO10I=1,10")), "DO|10|I|=|1|,|10");
  EXPECT_EQ(values(lex, fmtLine("DO 10, I = 1, 10")),
            "DO|10|,|I|=|1|,|10");
  EXPECT_EQ(values(lex, fmtLine("DO I = 1, 10")), "DO|I|=|1|,|10");
  // the label is digits only
  EXPECT_EQ(values(lex, fmtLine("DO 10 D1 = 1, 2")), "DO|10|D1|=|1|,|2");
  EXPECT_EQ(values(lex, fmtLine("DO 10 E5 = 1, 2")), "DO|10|E5|=|1|,|2");
  // names that look like keywords stay assignment targets
  auto toks = lex.tokenize(fmtLine("IF(I) = 1") + fmtLine("REAL = 2.0") +
                           fmtLine("DO = 1") + fmtLine("REAL X = 1") +
                           fmtLine("CALL S (1) = 2"));
  std::vector<TT> expect = {
      TT::IF, TT::LPAREN, TT::IDENTIFIER, TT::RPAREN, TT::EQUALS,
      TT::INT_LITERAL, TT::NEWLINE,
      TT::REAL, TT::EQUALS, TT::RL_LITERAL, TT::NEWLINE,
      TT::DO, TT::EQUALS, TT::INT_LITERAL, TT::NEWLINE,
      TT::IDENTIFIER, TT::EQUALS, TT::INT_LITERAL, TT::NEWLINE,
      TT::IDENTIFIER, TT::LPAREN, TT::INT_LITERAL, TT::RPAREN, TT::EQUALS,
      TT::INT_LITERAL, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[15].value, "REALX");
  EXPECT_EQ(toks[19].value, "CALLS");
}

TEST_F(LexerTest, TypeStatementLengthAndFunctionHeader) {
  Lexer lex(cfg);
  // the length is digits only: REAL*8E1 declares E1 (gfortran)
  EXPECT_EQ(values(lex, fmtLine("REAL*8 E1, D2")), "REAL|*|8|E1|,|D2");
  EXPECT_EQ(values(lex, fmtLine("CHARACTER*8 D1E2")), "CHARACTER|*|8|D1E2");
  EXPECT_EQ(values(lex, fmtLine("X = REAL*8E1")), "X|=|REAL|*|8E1");
  // a typed FUNCTION header where a unit may start, else a declaration
  EXPECT_EQ(values(lex, fmtLine("REAL FUNCTION F(X)") + fmtLine("END") +
                        fmtLine("INTEGER*4 FUNCTION G(A, B)") +
                        fmtLine("REAL FUNCTION H(10)")),
            "REAL|FUNCTION|F|(|X|)|END|INTEGER|*|4|FUNCTION|G|(|A|,|B|)|"
            "REAL|FUNCTIONH|(|10|)");
  EXPECT_EQ(values(lex, fmtLine("INTEGER FUNCTION G(3)")),
            "INTEGER|FUNCTIONG|(|3|)");
  EXPECT_EQ(values(lex, fmtLine("REAL FUNCTION Q")), "REAL|FUNCTIONQ");
  EXPECT_EQ(values(lex, fmtLine("INTERFACE") +
                        fmtLine("DOUBLE PRECISION FUNCTION F(X)") +
                        fmtLine("END FUNCTION") +
                        fmtLine("CHARACTER*(*) FUNCTION G()")),
            "INTERFACE|DOUBLEPRECISION|FUNCTION|F|(|X|)|END|FUNCTION|"
            "CHARACTER|*|(|*|)|FUNCTION|G|(|)");
}

TEST_F(LexerTest, HollerithCountWithBlanks) {
  Lexer lex(cfg);
  std::string src = fmtLine("DATA C /1 0HABCDEFGHIJ/, D /2 HX Y/");
  auto toks = lex.tokenize(src);
  ASSERT_GE(toks.size(), 9u);
  EXPECT_EQ(toks[3].type, TT::HOLLERITH);
  EXPECT_EQ(toks[3].value, "10HABCDEFGHIJ");
  EXPECT_EQ(toks[8].type, TT::HOLLERITH);
  EXPECT_EQ(toks[8].value, "2HX ");
  // the count on the line before the H
  src = fmtLine("CALL S(1") + "     +2HABCDEFGHIJKL)\n";
  toks = lex.tokenize(src);
  EXPECT_EQ(toks[3].value, "12HABCDEFGHIJKL");
  EXPECT_EQ(toks[3].lno, 0);
  // no count: the end of a name, the fraction of a real, a type length
  EXPECT_EQ(values(lex, fmtLine("DO 10 H = 1, 2")), "DO|10|H|=|1|,|2");
  EXPECT_EQ(values(lex, fmtLine("CHARACTER*8 HX")), "CHARACTER|*|8|HX");
  EXPECT_EQ(values(lex, fmtLine("REAL*8 H")), "REAL|*|8|H");
  EXPECT_EQ(values(lex, fmtLine("X = A2 H")), "X|=|A2H");
  // after a dotted operator it is one
  toks = lex.tokenize(fmtLine("IF (C .EQ. 2HAB) STOP"));
  EXPECT_EQ(toks[4].type, TT::HOLLERITH);
  EXPECT_EQ(lex_error(lex, fmtLine("X = 0 HABC")),
            "line 1: invalid Hollerith constant '0HABC'");
}

TEST_F(LexerTest, FormatAndBozWithBlanks) {
  Lexer lex(cfg);
  // FORMAT spelled with blanks or over a line keeps its text
  std::string src = fmtLabel("100", "F O R M A T (I 5, 2H A)") +
                    fmtLabel("200", "FOR") + "     $MAT (I5)\n";
  auto toks = lex.tokenize(src);
  std::vector<TT> expect = {TT::LABEL, TT::FORMAT, TT::FORMAT_SPEC,
                            TT::NEWLINE, TT::LABEL, TT::FORMAT,
                            TT::FORMAT_SPEC, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[2].value, "(I 5, 2H A)");
  EXPECT_EQ(toks[5].value, "FORMAT");
  EXPECT_EQ(values(lex, fmtLine("DATA I, J /Z '1 F', B'1'/")),
            "DATA|I|,|J|/|Z'1 F'|,|B'1'|/");
}

TEST_F(LexerTest, BlankJoinedErrorsShowTheJoinedText) {
  Lexer lex(cfg);
  EXPECT_EQ(lex_error(lex, fmtLine("X = 1.0 E") + "     +X\n"),
            "line 1: malformed exponent in '1.0EX'");
  EXPECT_EQ(lex_error(lex, fmtLine("X = 1") + "     +.0E + Y\n"),
            "line 1: malformed exponent in '1.0E+Y'");
}

// ============================================================
// Bug: lexer-boz-continued (ADR-041) and lexer-blank-followups (ADR-043)
// ============================================================

// A BOZ letter ending a line, or digits split by the line end, go on on
// the continuation line (gfortran -std=legacy reads Z'1F' = 31 for each);
// the line ends and pad blanks are not kept among the digits.
TEST_F(LexerTest, BozContinuedOnTheNextLine) {
  Lexer lex(cfg);
  EXPECT_EQ(values(lex, fmtLine("DATA I /Z") + "     $'1F'/\n"),
            "DATA|I|/|Z'1F'|/");
  EXPECT_EQ(values(lex, fmtLine("DATA I /Z'1") + "     $F'/\n"),
            "DATA|I|/|Z'1F'|/");
  EXPECT_EQ(values(lex, fmtLine("DATA I /Z '") + "     $1 F'/\n"),
            "DATA|I|/|Z'1 F'|/");
  EXPECT_EQ(values(lex, fmtLine("DATA I /O") + "C comment\n" +
                        "     $  \"17\", B'1\n" + "     $\n" + "     $01'/\n"),
            "DATA|I|/|O\"17\"|,|B'101'|/");
  auto toks = lex.tokenize(fmtLine("I = INT(Z") + "     $'1F')\n");
  EXPECT_EQ(toks[4].type, TT::BOZ_LITERAL);
  EXPECT_EQ(toks[4].lno, 0); // the line of its letter
  // the end of a name stays a name
  toks = lex.tokenize(fmtLine("C = AZ") + "     $'1F'\n");
  std::vector<TT> expect = {TT::IDENTIFIER, TT::EQUALS, TT::IDENTIFIER,
                            TT::CHR_LITERAL, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(lex_error(lex, fmtLine("DATA I /Z'1") + "     $G'/\n"),
            "line 1: invalid digit 'G' in BOZ constant Z'1G'");
  EXPECT_EQ(lex_error(lex, fmtLine("DATA I /X") + "     $'FF'/\n"),
            "line 1: hexadecimal constant X'FF' uses the nonstandard X "
            "instead of Z");
  EXPECT_EQ(lex_error(lex, fmtLine("DATA I /Z'1") + fmtLine("END")),
            "line 1: unterminated BOZ constant Z'1");
}

// Inside a FORMAT specification a Hollerith count may hold blanks and go
// on on the next line (gfortran prints ABCDEFGHIJ); digits after a letter,
// digit or '.' are no count (I5 2HAB is I52 HAB, rejected by both).
TEST_F(LexerTest, FormatHollerithCountWithBlanks) {
  Lexer lex(cfg);
  EXPECT_EQ(values(lex, fmtLabel("100", "FORMAT (1 0H(((((((((()")),
            "100|FORMAT|(1 0H(((((((((()");
  EXPECT_EQ(values(lex, fmtLabel("100", "FORMAT (1X, 1") +
                        "     $ 0 H(((((((((()\n"),
            "100|FORMAT|(1X, 1|0 H(((((((((()");
  // a count right after quoted or Hollerith text
  EXPECT_EQ(values(lex, fmtLabel("100", "FORMAT ('X'1 H(, 2HAB3H)))X)")),
            "100|FORMAT|('X'1 H(, 2HAB3H)))X)");
  EXPECT_EQ(values(lex, fmtLabel("100", "FORMAT (5 X, F5.1 2X)")),
            "100|FORMAT|(5 X, F5.1 2X)");
  EXPECT_EQ(lex_error(lex, fmtLabel("100", "FORMAT (I5 2H)A)")),
            "line 1: unexpected text after FORMAT specification");
  EXPECT_EQ(lex_error(lex, fmtLabel("100", "FORMAT (1X, 0 H()")),
            "line 1: invalid Hollerith constant '0 H()'");
  // the count continued on a line whose text is too short
  EXPECT_EQ(lex_error(lex, fmtLabel("100", "FORMAT (2") + "     $00HAB\n"),
            "line 2: invalid Hollerith constant '00HAB'");
}

// STOP 4HABCD: the Hollerith code gfortran reads (and rejects as a STOP
// code); STOP4HAB = 1 stays an assignment, as in gfortran.
TEST_F(LexerTest, StopHollerithCode) {
  Lexer lex(cfg);
  auto toks = lex.tokenize(fmtLine("STOP 4HABCD") + fmtLine("PAUSE 2 HXY") +
                           fmtLine("IF (L) STOP4HA+B"));
  std::vector<TT> expect = {
      TT::STOP, TT::HOLLERITH, TT::NEWLINE, TT::PAUSE, TT::HOLLERITH,
      TT::NEWLINE, TT::IF, TT::LPAREN, TT::IDENTIFIER, TT::RPAREN, TT::STOP,
      TT::HOLLERITH, TT::NEWLINE};
  EXPECT_EQ(types(toks), expect);
  EXPECT_EQ(toks[1].value, "4HABCD");
  EXPECT_EQ(toks[4].value, "2HXY");
  EXPECT_EQ(toks[11].value, "4HA+B");
  EXPECT_EQ(values(lex, fmtLine("STOP4HAB = 1")), "STOP4HAB|=|1");
  EXPECT_EQ(values(lex, fmtLine("STOP 1 2 3")), "STOP|123");
  EXPECT_EQ(values(lex, fmtLine("STOP H")), "STOP|H");
  EXPECT_EQ(lex_error(lex, fmtLine("STOP 0HAB")),
            "line 1: invalid Hollerith constant '0HAB'");
}

// gfortran: a typed FUNCTION header is the whole statement; INTEGER
// FUNCTIONA(N), M declares the array FUNCTIONA and M.
TEST_F(LexerTest, FunctionHeaderEndsTheStatement) {
  Lexer lex(cfg);
  EXPECT_EQ(values(lex, fmtLine("INTEGER FUNCTIONA(N), M")),
            "INTEGER|FUNCTIONA|(|N|)|,|M");
  EXPECT_EQ(values(lex, fmtLine("INTEGER FUNCTIONA(N)")),
            "INTEGER|FUNCTION|A|(|N|)");
  // not at a unit start: tokenize(..., unit_start = false), a REPL block
  // without END (ADR-037)
  auto toks = lex.tokenize(fmtLine("INTEGER FUNCTIONA(N)"), 0, false);
  EXPECT_EQ(toks[1].type, TT::IDENTIFIER);
  EXPECT_EQ(toks[1].value, "FUNCTIONA");
}
