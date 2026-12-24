#include <chrono>
#include <initializer_list>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ast.h>
#include <ast_debug_printer.h>
#include <format.h>
#include <parser.h>

#include <parser_fixture.h>

// I/O statements and FORMAT (parser slice D). Expected acceptance and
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

const char* spec_name(IOS kind) {
  static const char* names[] = {
    "UNIT", "FMT", "REC", "IOSTAT", "ERR", "END", "FILE", "STATUS",
    "ACCESS", "FORM", "RECL", "BLANK", "EXIST", "OPENED", "NUMBER", "NAMED",
    "NAME", "SEQUENTIAL", "DIRECT", "FORMATTED", "UNFORMATTED", "NEXTREC",
    "ACTION", "POSITION",
  };
  return names[static_cast<int>(kind)];
}

// "UNIT:6 FMT=100 IOSTAT:IOS": a label target after '=', a value after ':'
std::string specs(const IoStmt& node) {
  std::string out;
  for (const IoSpec& spec : node.specs) {
    out += out.empty() ? "" : " ";
    out += spec_name(spec.kind);
    out += spec.value == nullptr ? "=" + std::to_string(spec.target)
                                 : ":" + sexpr(spec.value);
  }
  return out;
}

std::string items(const IoStmt& node) {
  std::string out;
  for (const ASTNode* item : node.items)
    out += (out.empty() ? "" : " ") + sexpr(item);
  return out;
}

} // namespace

struct ParserIoTest : ParserTest {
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

  // the I/O statement of "decls; stmt; END", the last statement before END
  // targets: statements after stmt that define the labels it references
  const IoStmt& io(
      const std::string& stmt,
      std::initializer_list<std::string> decls = {},
      std::initializer_list<std::string> targets = {})
  {
    std::string text;
    for (const std::string& d : decls)
      text += source({d});
    text += source({stmt});
    for (const std::string& t : targets)
      text += source({t});
    text += source({"END"});
    mTree = parse(text);
    const CmpStmt& b = body(*mTree);
    for (std::size_t i = b.stmts.size(); i-- > 0;)
      if (auto* node = dynamic_cast<const IoStmt*>(b.stmts[i])) return *node;
    throw std::logic_error("no I/O statement in " + text);
  }

  // stmt with FORMAT 100 and branch targets 10, 98 and 99 after it
  const IoStmt& labelled_io(const std::string& stmt) {
    return io(stmt, {}, {"  100 FORMAT (I5)", "   10 CONTINUE",
                         "   98 CONTINUE", "   99 CONTINUE"});
  }

  std::string printed() {
    std::ostringstream out;
    ASTPrinter().print(out, mTree.get());
    return out.str();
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
// READ, WRITE, PRINT
// ============================================================

TEST_F(ParserIoTest, ReadForms) {
  const IoStmt* r = &io("READ (5, *) X");
  EXPECT_NE(dynamic_cast<const Read*>(r), nullptr);
  EXPECT_EQ(specs(*r), "UNIT:5 FMT:*");
  EXPECT_EQ(items(*r), "X");
  r = &labelled_io("READ (UNIT=5, FMT=100, END=99, ERR=98, IOSTAT=IOS) I");
  EXPECT_EQ(specs(*r), "UNIT:5 FMT=100 END=99 ERR=98 IOSTAT:IOS");
  r = &labelled_io("READ (FMT=100, UNIT=5) I");
  EXPECT_EQ(specs(*r), "FMT=100 UNIT:5");
  r = &labelled_io("READ (5, FMT=100) I");
  EXPECT_EQ(specs(*r), "UNIT:5 FMT=100");
  r = &io("READ *, X, Y");
  EXPECT_EQ(specs(*r), "FMT:*");
  EXPECT_EQ(items(*r), "X Y");
  r = &labelled_io("READ 100, I");
  EXPECT_EQ(specs(*r), "FMT=100");
  r = &labelled_io("READ 100");
  EXPECT_TRUE(r->items.empty());
  r = &io("READ *");
  EXPECT_EQ(specs(*r), "FMT:*");
  // unformatted, direct access; the comma after the list is gfortran's
  r = &io("READ (5) X");
  EXPECT_EQ(specs(*r), "UNIT:5");
  r = &labelled_io("READ (5, 100, REC=I+1) I");
  EXPECT_EQ(specs(*r), "UNIT:5 FMT=100 REC:(+ I 1)");
  r = &io("READ (5, *), X");
  EXPECT_EQ(items(*r), "X");
  r = &labelled_io("read (unit=5, fmt=*, end=10) x");
  EXPECT_EQ(specs(*r), "UNIT:5 FMT:* END=10");
  r = &io("READ (*, *) X");
  EXPECT_EQ(specs(*r), "UNIT:* FMT:*");
  r = &io("READ (UNIT=*, FMT=*) X");
  EXPECT_EQ(specs(*r), "UNIT:* FMT:*");
}

TEST_F(ParserIoTest, WriteAndPrintForms) {
  const IoStmt* w = &io("WRITE (6, *)");
  EXPECT_NE(dynamic_cast<const Write*>(w), nullptr);
  EXPECT_TRUE(w->items.empty());
  w = &labelled_io("WRITE (6, 100, ERR=10, IOSTAT=I, REC=2) I");
  EXPECT_EQ(specs(*w), "UNIT:6 FMT=100 ERR=10 IOSTAT:I REC:2");
  w = &labelled_io("WRITE (FMT=100, UNIT=6) I");
  EXPECT_EQ(specs(*w), "FMT=100 UNIT:6");
  w = &io("WRITE (6) X, Y");
  EXPECT_EQ(specs(*w), "UNIT:6");
  w = &io("WRITE (6, *), X");
  EXPECT_EQ(items(*w), "X");
  w = &io("WRITE (6, *) X+1, 'abc', 2*3, SIN(X), (1.0, 2.0), .TRUE.");
  EXPECT_EQ(items(*w), "(+ X 1) 'abc' (* 2 3) SIN(X) (1.0,2.0) .TRUE.");
  const IoStmt* p = &io("PRINT *, X");
  EXPECT_NE(dynamic_cast<const Print*>(p), nullptr);
  EXPECT_EQ(specs(*p), "FMT:*");
  p = &io("PRINT *");
  EXPECT_TRUE(p->items.empty());
  p = &labelled_io("PRINT 100, I, J");
  EXPECT_EQ(specs(*p), "FMT=100");
  EXPECT_EQ(items(*p), "I J");
  p = &labelled_io("PRINT 100");
  EXPECT_EQ(specs(*p), "FMT=100");
}

TEST_F(ParserIoTest, ControlListErrors) {
  expect_errors({
    {{"READ (UNIT=5, 100) I"},
     "line 1: positional specifier after a NAME= specifier in READ"},
    {{"READ (FMT=100, 5) I"},
     "line 1: positional specifier after a NAME= specifier in READ"},
    {{"READ (5, *, 10) X"},
     "line 1: too many positional specifiers in READ"},
    {{"READ (FMT=100) I"}, "line 1: READ needs a UNIT= specifier"},
    {{"READ () X"}, "line 1: unexpected ')'"},
    {{"READ (5, *, ) X"}, "line 1: unexpected ')'"},
    {{"READ (UNIT=5, UNIT=6) X"}, "line 1: duplicate UNIT= specifier"},
    {{"READ (5, *, FMT=*) X"}, "line 1: duplicate FMT= specifier"},
    {{"READ (5, *, ERR=10, ERR=10) X"}, "line 1: duplicate ERR= specifier"},
    {{"READ (5, *, FOO=1) X"}, "line 1: unknown specifier 'FOO' in READ"},
    {{"READ (5, *, FILE='x') X"}, "line 1: FILE= is not allowed in READ"},
    {{"WRITE (6, *, END=10) X"}, "line 1: END= is not allowed in WRITE"},
    {{"READ (5, *, REC=3) X"},
     "line 1: REC= is not allowed with list-directed FMT=*"},
    {{"READ (5, 100, REC=1, END=10) I"},
     "line 1: END= is not allowed with REC="},
    {{"READ (*) X"}, "line 1: UNIT=* needs a format"},
    {{"WRITE (*) X"}, "line 1: UNIT=* needs a format"},
    {{"READ (5, *, IOSTAT=X) I"}, "line 1: IOSTAT= must be INTEGER, not REAL"},
    {{"READ (5, *, IOSTAT=1) I"},
     "line 1: IOSTAT= must be a variable, array element or substring"},
    {{"PARAMETER (K=1)", "READ (5, *, IOSTAT=K) I"},
     "line 2: PARAMETER 'K' cannot be defined by IOSTAT="},
    {{"INTEGER K(3)", "READ (5, *, IOSTAT=K) I"},
     "line 2: IOSTAT= must be scalar, not the array 'K'"},
    {{"READ (5, *, ERR=K) I"}, "line 1: expected a statement label, found 'K'"},
    {{"READ (5, *, END=0) I"}, "line 1: invalid statement label '0'"},
    {{"READ (5, 100, REC=1.0) I"}, "line 1: REC= must be INTEGER, not REAL"},
    {{"WRITE (6, *, ADVANCE='NO') X"},
     "line 1: specifier 'ADVANCE' (Fortran 90 or later) is not supported in "
     "WRITE"},
    {{"WRITE *, X"}, "line 1: WRITE needs a control list in parentheses"},
    {{"WRITE 100, I"}, "line 1: WRITE needs a control list in parentheses"},
    {{"READ * X"}, "line 1: expected ',' after the format of READ"},
    {{"PRINT *,"}, "line 1: ',' without an I/O list after it in PRINT"},
    {{"READ (5, *) X,"}, "line 1: unexpected end of statement"},
    {{"WRITE (6, *) X,,Y"}, "line 1: unexpected ','"},
    {{"PRINT (6, *) X"}, "line 1: expected ')', found ','"},
    // INTEGER*2 and INTEGER*8 IOSTAT= variables are accepted (gfortran)
    {{"INTEGER*2 K", "INTEGER*8 L", "READ (5, *, IOSTAT=K) I",
      "WRITE (6, *, IOSTAT=L) I"}, ""},
    {{"INTEGER K(3)", "READ (5, *, IOSTAT=K(1)) I"}, ""},
  });
}

TEST_F(ParserIoTest, UnitsAndInternalFiles) {
  const IoStmt* r = &io("READ (C(2:5), '(I3)') I", {"CHARACTER*10 C"});
  EXPECT_EQ(specs(*r), "UNIT:C{2:5} FMT:'(I3)'");
  r = &io("WRITE (C, *) I", {"CHARACTER*10 C(5)"});
  EXPECT_EQ(specs(*r), "UNIT:C FMT:*");
  expect_errors({
    {{"CHARACTER*10 C", "READ (C, 100) I", "  100 FORMAT (I5)"}, ""},
    {{"CHARACTER*10 C(5)", "WRITE (C(2), *) I"}, ""},
    {{"READ (I+1, *) X"}, ""},
    {{"INTEGER*2 K", "INTEGER*8 L", "READ (K, *) X", "WRITE (L, *) X"}, ""},
    {{"READ (IFUN(1), *) X"}, ""},
    {{"READ (5.0, *) X"},
     "line 1: UNIT must be an INTEGER expression or a CHARACTER variable, "
     "not REAL"},
    {{"LOGICAL L", "READ (L, *) X"},
     "line 2: UNIT must be an INTEGER expression or a CHARACTER variable, "
     "not LOGICAL"},
    {{"READ ('123', *) I"},
     "line 1: an internal file must be a CHARACTER variable, array element, "
     "substring or array"},
    {{"CHARACTER*10 C", "READ (C//'x', *) I"},
     "line 2: an internal file must be a CHARACTER variable, array element, "
     "substring or array"},
    {{"CHARACTER*3 C", "PARAMETER (C='123')", "WRITE (C, *) I"},
     "line 3: an internal file must be a CHARACTER variable, array element, "
     "substring or array"},
    {{"CHARACTER*10 C", "READ (C) X"},
     "line 2: an internal file needs a format"},
    {{"CHARACTER*10 C", "READ (C, 100, REC=1) I", "  100 FORMAT (I5)"},
     "line 2: REC= is not allowed with an internal file"},
  });
}

TEST_F(ParserIoTest, FormatIdentifiers) {
  const IoStmt* r = &io("WRITE (6, IF) I", {"ASSIGN 100 TO IF",
                                            "  100 FORMAT (I5)"});
  EXPECT_EQ(specs(*r), "UNIT:6 FMT:IF");
  EXPECT_EQ(r->format, nullptr);
  r = &io("PRINT F, X", {"CHARACTER*10 F"});
  EXPECT_EQ(specs(*r), "FMT:F");
  EXPECT_EQ(r->format, nullptr);
  expect_errors({
    // arrays of any type and array elements (formats stored by DATA)
    {{"CHARACTER*10 F(3)", "READ (5, F) I", "PRINT F(2), I"}, ""},
    {{"INTEGER F(3)", "REAL G(3)", "LOGICAL H(2)", "PRINT F, X",
      "PRINT G(1), X", "PRINT H, X"}, ""},
    {{"CHARACTER*8 F", "PRINT F(1:4), X", "PRINT F // ')', X"}, ""},
    {{"READ (5, K) I", "ASSIGN 100 TO K", "  100 FORMAT (I5)"}, ""},
    {{"READ (5, K) I"},
     "line 1: variable 'K' used as a format is never given a FORMAT label "
     "by ASSIGN"},
    {{"PRINT K, I"},
     "line 1: variable 'K' used as a format is never given a FORMAT label "
     "by ASSIGN"},
    {{"READ (5, X) I"},
     "line 1: a format must be a statement label, '*', a CHARACTER "
     "expression, an array or an INTEGER variable assigned a FORMAT label, "
     "not REAL"},
    {{"LOGICAL F", "PRINT F, X"},
     "line 2: a format must be a statement label, '*', a CHARACTER "
     "expression, an array or an INTEGER variable assigned a FORMAT label, "
     "not LOGICAL"},
    {{"READ (5, 100+0) I"},
     "line 1: a format must be a statement label, '*', a CHARACTER "
     "expression, an array or an INTEGER variable assigned a FORMAT label, "
     "not INTEGER"},
    {{"PARAMETER (K=100)", "PRINT K, X"},
     "line 2: a format must be a statement label, '*', a CHARACTER "
     "expression, an array or an INTEGER variable assigned a FORMAT label, "
     "not INTEGER"},
    {{"READ (5, 0) I"}, "line 1: invalid statement label '0'"},
    {{"READ (5, 100000) I"}, "line 1: invalid statement label '100000'"},
    {{"READ (5, 4H(I5)) I"}, "line 1: a Hollerith constant cannot be a format"},
  });
}

TEST_F(ParserIoTest, ConstantCharacterFormatsAreParsed) {
  const IoStmt* w = &io("WRITE (6, '(I5, ''x'', 2(F8.2))') I");
  ASSERT_NE(w->format, nullptr);
  EXPECT_EQ(w->format->text, "(I5, 'x', 2(F8.2))");
  EXPECT_EQ(format_items_text(w->format->text, w->format->items),
            "I5,'x',2(F8.2)");
  w = &io("PRINT FMT, X", {"CHARACTER*(*) FMT",
                           "PARAMETER (FMT = '(1X, ''x = '', F8.3)')"});
  ASSERT_NE(w->format, nullptr);
  EXPECT_EQ(format_items_text(w->format->text, w->format->items),
            "1X,'x = ',F8.3");
  // a PARAMETER takes its declared length: '(I5)XXX' is '(I5)'
  w = &io("PRINT FMT, 1", {"CHARACTER*4 FMT", "PARAMETER (FMT = '(I5)XXX')"});
  ASSERT_NE(w->format, nullptr);
  EXPECT_EQ(w->format->text, "(I5)");
  w = &io("WRITE (6, FMT='(' // 'A' // ')') 'x'");
  ASSERT_NE(w->format, nullptr);
  EXPECT_EQ(w->format->text, "(A)");
  // text after the ')' is ignored, as by gfortran
  w = &io("WRITE (6, '  (I5) junk') I");
  ASSERT_NE(w->format, nullptr);
  w = &io("WRITE (6, \"(I5, 'x')\") I");
  ASSERT_NE(w->format, nullptr);
  expect_errors({
    {{"READ (5, '(I)') I"},
     "line 1: nonnegative width required in the format"},
    {{"READ (5, 'I5') I"}, "line 1: a format must start with '('"},
    {{"PRINT '(Q)', 'x'"}, "line 1: unexpected 'Q' in the format"},
    {{"WRITE (6, '') I"}, "line 1: a format must start with '('"},
    {{"WRITE (6, '(I5') I"},
     "line 1: unexpected end of the format (missing ')')"},
    {{"WRITE (6, '(I5, ''x'', Q)') I"}, "line 1: unexpected 'Q' in the format"},
    {{"READ (5, '(' // 'I)') I"},
     "line 1: nonnegative width required in the format"},
    {{"CHARACTER*(*) F", "PARAMETER (F='(Q)')", "PRINT F, X"},
     "line 3: unexpected 'Q' in the format"},
    {{"CHARACTER*3 F", "PARAMETER (F='(I5)')", "PRINT F, 1"},
     "line 3: unexpected end of the format (missing ')')"},
    // a variable format is left to the interpreter
    {{"CHARACTER*20 F", "F = '(Q)'", "PRINT F, 1"}, ""},
  });
}

// A substring of a constant format (Fortran 90, gfortran -std=legacy) is
// folded and parsed like the constant; out-of-range constant bounds are
// errors, as for any substring of a fixed length (gfortran: Substring end
// index exceeds the string length).
TEST_F(ParserIoTest, SubstringOfConstantFormat) {
  const IoStmt* p = &io("PRINT '(I5)X'(1:4), 1");
  ASSERT_NE(p->format, nullptr);
  EXPECT_EQ(p->format->text, "(I5)");
  EXPECT_EQ(sexpr(p->spec(IOS::FMT)->value), "'(I5)X'{1:4}");
  p = &io("WRITE (6, FMT='((I5))X'(2:K)) 1",
          {"PARAMETER (K = 5)"});
  ASSERT_NE(p->format, nullptr);
  EXPECT_EQ(p->format->text, "(I5)");
  p = &io("PRINT F(:4), 1", {"CHARACTER*6 F", "PARAMETER (F = '(I5)XY')"});
  ASSERT_NE(p->format, nullptr);
  EXPECT_EQ(p->format->text, "(I5)");
  p = &io("PRINT G, 1", {"CHARACTER*(*) G",
                         "PARAMETER (G = '(I5,I3)'(1:3) // ')')"});
  ASSERT_NE(p->format, nullptr);
  EXPECT_EQ(p->format->text, "(I5)");
  p = &io("PRINT '(I5' // ')X'(1:1), 1");
  ASSERT_NE(p->format, nullptr);
  EXPECT_EQ(p->format->text, "(I5)");
  // non-constant bounds leave the format to the interpreter
  p = &io("PRINT '(I5)'(I:4), 1");
  EXPECT_EQ(p->format, nullptr);
  expect_errors({
    {{"CHARACTER*4 C", "C = 'ABC'(2:3)", "PRINT *, 'ABC'(2:), C(1:4)",
      "OPEN (1, FILE='ABC'(1:2))"}, ""},
    // zero-length substrings need no bounds in range
    {{"CHARACTER*4 C", "C = 'ABC'(9:2)", "C = C(10:2)"}, ""},
    {{"PRINT '(I5,I3)'(1:4), 1"},
     "line 1: unexpected end of the format (missing ')')"},
    {{"PRINT '(I5)'(4:1), 1"}, "line 1: a format must start with '('"},
    {{"PRINT '(I5)'(1:9), 1"},
     "line 1: substring end index 9 exceeds the length 4 of the string"},
    {{"PRINT '(I5)'(0:4), 1"},
     "line 1: substring start index 0 is less than one"},
    {{"CHARACTER*4 C", "C = 'ABC'(2:4)"},
     "line 2: substring end index 4 exceeds the length 3 of the string"},
    {{"CHARACTER*9 C", "X = LEN(C(1:10))"},
     "line 2: substring end index 10 exceeds the length 9 of the string"},
    {{"CHARACTER*9 C(2)", "C(1)(0:) = 'A'"},
     "line 2: substring start index 0 is less than one"},
    {{"CHARACTER*(*) F", "PARAMETER (F = '(I5)')", "PRINT F(2:6), 1"},
     "line 3: substring end index 6 exceeds the length 4 of the string"},
    {{"PRINT '(I5)X'(1:4.0), 1"},
     "line 1: substring end index must be INTEGER, not REAL"},
    {{"CHARACTER*9 C", "C = C(.TRUE.:2)"},
     "line 2: substring start index must be INTEGER, not LOGICAL"},
    {{"CHARACTER*9 C", "INTEGER*2 K", "C = C(K:K+1)"}, ""},
    {{"READ ('ABC'(1:2), *) I"},
     "line 1: an internal file must be a CHARACTER variable, array element, "
     "substring or array"},
    {{"READ *, 'ABC'(1:2)"},
     "line 1: READ item must be a variable, array element, substring, array "
     "or implied DO list"},
    // gfortran: Expected comma in I/O list
    {{"PRINT ('(I5)')(1:4), 1"},
     "line 1: expected ',' after the format of PRINT"},
    {{"PRINT '(I5)'(1:4)(1:4), 1"},
     "line 1: expected ',' after the format of PRINT"},
  });
}

// ============================================================
// I/O lists
// ============================================================

TEST_F(ParserIoTest, InputItems) {
  const IoStmt* r = &io("READ *, N, (A(I), I=1,N), C(1:2), B",
                        {"DIMENSION A(10), B(3)", "CHARACTER*5 C"});
  EXPECT_EQ(items(*r), "N (A[I],I=1,N) C{1:2} B");
  expect_errors({
    {{"CHARACTER*5 C(3)", "READ *, C(1)(1:2)"}, ""},
    {{"READ *, (I, I=1,3)"}, ""},
    {{"FUNCTION F()", "READ *, F"}, ""},
    {{"SUBROUTINE S(X)", "READ *, X"}, ""},
    {{"LOGICAL L", "COMPLEX Z", "READ *, L, Z"}, ""},
    {{"READ *, 1"},
     "line 1: READ item must be a variable, array element, substring, array "
     "or implied DO list"},
    {{"READ *, X+1"},
     "line 1: READ item must be a variable, array element, substring, array "
     "or implied DO list"},
    {{"READ *, (X)"},
     "line 1: READ item must be a variable, array element, substring, array "
     "or implied DO list"},
    {{"READ *, SIN(X)"},
     "line 1: READ item must be a variable, array element, substring, array "
     "or implied DO list"},
    {{"READ *, 'abc'"},
     "line 1: READ item must be a variable, array element, substring, array "
     "or implied DO list"},
    {{"READ *, (1.0, 2.0)"},
     "line 1: READ item must be a variable, array element, substring, array "
     "or implied DO list"},
    {{"DIMENSION A(3)", "READ *, (A(I)+1, I=1,3)"},
     "line 2: READ item must be a variable, array element, substring, array "
     "or implied DO list"},
    {{"DIMENSION A(3)", "READ *, ((A(I)), I=1,3)"},
     "line 2: READ item must be a variable, array element, substring, array "
     "or implied DO list"},
    {{"PARAMETER (K=1)", "READ *, K"},
     "line 2: PARAMETER 'K' cannot be defined by READ"},
    {{"EXTERNAL F", "READ *, F"},
     "line 2: procedure 'F' requires an argument list"},
    {{"SUBROUTINE S(A)", "DIMENSION A(*)", "READ (5, *) A"},
     "line 3: assumed-size array 'A' cannot be an I/O list item without "
     "subscripts"},
  });
}

TEST_F(ParserIoTest, OutputItemsAndParenthesisAmbiguity) {
  const IoStmt* w = &io("WRITE (6, *) (X+1)*2, (X), (1.0, 2.0), (1, 2)");
  EXPECT_EQ(items(*w), "(* (+ X 1) 2) X (1.0,2.0) (1,2)");
  w = &io("WRITE (6, *) ((A(I,J), I=1,3), J=1,3), (A(1,K), B(K), K=1,3,2)",
          {"DIMENSION A(3,3), B(3)"});
  EXPECT_EQ(items(*w),
            "((A[I,J],I=1,3),J=1,3) (A[1,K],B[K],K=1,3,2)");
  // an implied DO whose first items look like a complex constant
  w = &io("PRINT *, (1, 2, I=1,2), (1.0, I=1,2), ((1.0, 2.0), I=1,2)");
  EXPECT_EQ(items(*w), "(1,2,I=1,2) (1.0,I=1,2) ((1.0,2.0),I=1,2)");
  w = &io("PRINT *, ((A(I)+1)*2, I .EQ. 1, I=1,3)", {"DIMENSION A(3)"});
  EXPECT_EQ(items(*w), "((* (+ A[I] 1) 2),(eq I 1),I=1,3)");
  expect_errors({
    {{"SUBROUTINE S(A, N)", "DIMENSION A(*)",
      "WRITE (6, *) A(1), (A(I), I=1,N)"}, ""},
    {{"SUBROUTINE S(C)", "CHARACTER*(*) C", "WRITE (6, *) C"}, ""},
    {{"WRITE (6, *) 3Habc"}, ""},
    {{"WRITE (6, *) (X, Y)"}, "line 1: expected ')', found ','"},
    {{"WRITE (6, *) *"}, "line 1: unexpected '*'"},
    {{"SUBROUTINE S(A)", "DIMENSION A(*)", "WRITE (6, *) A"},
     "line 3: assumed-size array 'A' cannot be an I/O list item without "
     "subscripts"},
    {{"EXTERNAL F", "WRITE (6, *) F"},
     "line 2: procedure 'F' requires an argument list"},
  });
}

TEST_F(ParserIoTest, ImpliedDoRules) {
  expect_errors({
    {{"WRITE (6, *) (X, X=1.0,2.0)"}, ""},
    {{"DOUBLE PRECISION D", "WRITE (6, *) (D, D=1.0,2.0)"}, ""},
    {{"INTEGER*2 K", "WRITE (6, *) (K, K=1,2)"}, ""},
    {{"WRITE (6, *) (I, I=1,N), (I, I=1,2.5)"}, ""},
    {{"WRITE (6, *) ((I, I=1,2), I=1,2)"}, ""},
    {{"CHARACTER C", "WRITE (6, *) (C, C=1,2)"},
     "line 2: implied DO variable 'C' must be INTEGER, REAL or DOUBLE "
     "PRECISION"},
    {{"WRITE (6, *) (I, I=1,'a')"},
     "line 1: implied DO limits must be INTEGER, REAL or DOUBLE PRECISION, "
     "not CHARACTER*1"},
    {{"WRITE (6, *) (I=1,2)"}, "line 1: implied DO list without items"},
    {{"WRITE (6, *) (I, I=1)"}, "line 1: expected ',', found ')'"},
    {{"WRITE (6, *) (I, I=1,2,3,4)"}, "line 1: expected ')', found ','"},
    {{"DIMENSION K(3)", "WRITE (6, *) (I, K(1)=1,2)"},
     "line 2: expected ',', found '='"},
    {{"PARAMETER (K=1)", "WRITE (6, *) (I, K=1,2)"},
     "line 2: implied DO variable 'K' must be a scalar variable"},
    {{"WRITE (6, *) (I, I=1,2,0)"},
     "line 1: step of an implied DO cannot be zero"},
    {{"IMPLICIT NONE", "WRITE (6, *) (1, I=1,2)"},
     "line 2: symbol 'I' has no IMPLICIT type"},
    {{"LOGICAL L", "WRITE (6, *) (1, L=1,2)"},
     "line 2: implied DO variable 'L' must be INTEGER, REAL or DOUBLE "
     "PRECISION"},
  });
}

TEST_F(ParserIoTest, ActiveDoVariablesAreNotRedefined) {
  expect_errors({
    {{"DO 10 I = 1, 2", "READ *, I", "   10 CONTINUE"},
     "line 2: DO variable 'I' cannot be redefined by READ inside its loop"},
    {{"DO 10 I = 1, 2", "WRITE (6, *) (I, I=1,2)", "   10 CONTINUE"},
     "line 2: DO variable 'I' cannot be redefined by an implied DO inside "
     "its loop"},
    {{"DO 10 I = 1, 2", "WRITE (6, *, IOSTAT=I) X", "   10 CONTINUE"},
     "line 2: DO variable 'I' cannot be redefined by IOSTAT= inside its "
     "loop"},
    {{"DO 10 I = 1, 2", "REWIND (10, IOSTAT=I)", "   10 CONTINUE"},
     "line 2: DO variable 'I' cannot be redefined by IOSTAT= inside its "
     "loop"},
    {{"DO 10 I = 1, 2", "INQUIRE (10, NUMBER=I)", "   10 CONTINUE"},
     "line 2: DO variable 'I' cannot be redefined by NUMBER= inside its "
     "loop"},
    // reading an element subscripted by the DO variable is fine, and so is
    // writing the variable
    {{"DIMENSION A(3)", "DO 10 I = 1, 2", "READ *, A(I)",
      "   10 WRITE (6, *) I"}, ""},
  });
}

// ============================================================
// OPEN, CLOSE, INQUIRE, REWIND, BACKSPACE, ENDFILE
// ============================================================

TEST_F(ParserIoTest, OpenAndClose) {
  std::string text = source({"INTEGER IOS"}) +
      "      OPEN (UNIT=10, FILE='data.txt', STATUS='OLD',\n"
      "     +  ACCESS='SEQUENTIAL', FORM='FORMATTED', BLANK='NULL',\n"
      "     +  ERR=99, IOSTAT=IOS)\n" +
      source({"   99 CLOSE (10, STATUS='KEEP')", "END"});
  mTree = parse(text);
  const CmpStmt& b = body(*mTree);
  const IoStmt* o = as<Open>(b.stmts.at(1));
  EXPECT_EQ(specs(*o), "UNIT:10 FILE:'data.txt' STATUS:'OLD' "
            "ACCESS:'SEQUENTIAL' FORM:'FORMATTED' BLANK:'NULL' ERR=99 "
            "IOSTAT:IOS");
  const IoStmt* c = as<Close>(b.stmts.at(2));
  EXPECT_EQ(c->label, 99);
  EXPECT_EQ(specs(*c), "UNIT:10 STATUS:'KEEP'");
  expect_errors({
    {{"OPEN (10)"}, ""},
    {{"OPEN (10, FILE='x', ACCESS='DIRECT', RECL=80)"}, ""},
    {{"OPEN (10, FILE='x', ACCESS='DIRECT')"}, ""},
    {{"OPEN (10, STATUS='SCRATCH', FORM='unformatted', BLANK='ZERO')"},
     "line 1: BLANK= is not allowed with FORM='UNFORMATTED'"},
    {{"OPEN (10, FILE='x', STATUS='old')", "OPEN (11, STATUS='OLD  ')",
      "OPEN (12, STATUS='SCRATCH')", "OPEN (13, STATUS='UNKNOWN')"}, ""},
    {{"CHARACTER*8 S, F", "OPEN (10, FILE=F//'.dat', STATUS=S, RECL=N)"},
     ""},
    {{"INTEGER*8 K", "OPEN (K, FILE='x')", "OPEN (-1, FILE='x')"}, ""},
    {{"CLOSE (UNIT=10, STATUS='delete', IOSTAT=I, ERR=10)",
      "   10 CONTINUE"}, ""},
    {{"OPEN (FILE='x')"}, "line 1: OPEN needs a UNIT= specifier"},
    {{"OPEN (*, FILE='x')"}, "line 1: unexpected '*'"},
    {{"CHARACTER*4 C", "OPEN (C, FILE='x')"},
     "line 2: UNIT must be an INTEGER expression, not CHARACTER*4"},
    {{"OPEN (10, FMT=*)"}, "line 1: FMT= is not allowed in OPEN"},
    {{"OPEN (10, 'x')"}, "line 1: too many positional specifiers in OPEN"},
    {{"OPEN (10, FILE='x', STATUS='FOO')"},
     "line 1: STATUS= value 'FOO' in OPEN is not one of OLD, NEW, SCRATCH, "
     "REPLACE, UNKNOWN"},
    {{"OPEN (10, FILE='x', STATUS=' OLD')"},
     "line 1: STATUS= value ' OLD' in OPEN is not one of OLD, NEW, SCRATCH, "
     "REPLACE, UNKNOWN"},
    {{"CHARACTER*3 S", "PARAMETER (S='FOO')", "OPEN (10, STATUS=S)"},
     "line 3: STATUS= value 'FOO' in OPEN is not one of OLD, NEW, SCRATCH, "
     "REPLACE, UNKNOWN"},
    {{"OPEN (10, FILE='x', STATUS='SCRATCH')"},
     "line 1: OPEN with STATUS='SCRATCH' cannot have FILE="},
    {{"OPEN (10, STATUS='NEW')"}, "line 1: OPEN with STATUS='NEW' needs FILE="},
    {{"OPEN (10, ACCESS='RANDOM')"},
     "line 1: ACCESS= value 'RANDOM' in OPEN is not one of SEQUENTIAL, "
     "DIRECT, APPEND"},
    {{"OPEN (10, FORM='BINARY')"},
     "line 1: FORM= value 'BINARY' in OPEN is not one of FORMATTED, "
     "UNFORMATTED"},
    {{"OPEN (10, BLANK='NONE')"},
     "line 1: BLANK= value 'NONE' in OPEN is not one of NULL, ZERO"},
    {{"OPEN (10, RECL=0)"}, "line 1: RECL= must be positive"},
    {{"PARAMETER (N=2)", "OPEN (10, RECL=N-2)"},
     "line 2: RECL= must be positive"},
    {{"OPEN (10, RECL=8.0)"}, "line 1: RECL= must be INTEGER, not REAL"},
    {{"OPEN (10, FILE=3)"}, "line 1: FILE= must be CHARACTER, not INTEGER"},
    {{"OPEN (10, FILE=1H1)"},
     "line 1: FILE= must be CHARACTER, not a Hollerith constant"},
    {{"OPEN (10, FILE='x', STATUS=3HOLD)"},
     "line 1: STATUS= must be CHARACTER, not a Hollerith constant"},
    {{"CHARACTER*8 F(2)", "OPEN (10, FILE=F)"},
     "line 2: FILE= must be scalar, not the array 'F'"},
    {{"OPEN (10, FILE='x', FILE='y')"}, "line 1: duplicate FILE= specifier"},
    {{"OPEN (10, NAME='x')"}, "line 1: NAME= is not allowed in OPEN"},
    {{"OPEN (10, FILE='x', DELIM='NONE')"},
     "line 1: specifier 'DELIM' (Fortran 90 or later) is not supported "
     "in OPEN"},
    {{"OPEN 10"}, "line 1: OPEN needs a control list in parentheses"},
    {{"CLOSE (10, STATUS='OLD')"},
     "line 1: STATUS= value 'OLD' in CLOSE is not one of KEEP, DELETE"},
    {{"CLOSE (STATUS='KEEP')"}, "line 1: CLOSE needs a UNIT= specifier"},
    {{"CLOSE (10, FILE='x')"}, "line 1: FILE= is not allowed in CLOSE"},
    {{"CLOSE 10"}, "line 1: CLOSE needs a control list in parentheses"},
  });
}

// Legacy VAX and g77 code opens files with ACCESS='APPEND' and
// STATUS='REPLACE', and Fortran 90 ACTION= and POSITION=; gfortran
// -std=legacy accepts and checks them as here (ADR-030).
TEST_F(ParserIoTest, OpenLegacyAndActionPosition) {
  const IoStmt* o = &io("OPEN (10, FILE='log', ACCESS='APPEND',\n"
                        "     +  ACTION='WRITE', POSITION='APPEND')");
  EXPECT_EQ(specs(*o), "UNIT:10 FILE:'log' ACCESS:'APPEND' "
            "ACTION:'WRITE' POSITION:'APPEND'");
  EXPECT_EQ(sexpr(o->spec(IOS::ACTION)->value), "'WRITE'");
  o = &io("OPEN (UNIT=11, FILE=F, STATUS='REPLACE', POSITION=P)",
          {"CHARACTER*8 F, P"});
  EXPECT_EQ(specs(*o), "UNIT:11 FILE:F STATUS:'REPLACE' POSITION:P");
  expect_errors({
    {{"CHARACTER*9 C", "OPEN (10, FILE='x', ACCESS='append  ')",
      "OPEN (11, FILE='x', ACCESS='APPEND', RECL=80)",
      "OPEN (12, FILE='x', STATUS='replace', FORM='UNFORMATTED')",
      "OPEN (13, FILE='x', ACTION='READ')",
      "OPEN (14, FILE='x', ACTION='readwrite')",
      "OPEN (15, STATUS='SCRATCH', ACTION='WRITE')",
      "OPEN (16, FILE='x', POSITION='ASIS')",
      "OPEN (17, POSITION='rewind', ACCESS='SEQUENTIAL')",
      "OPEN (18, FILE='x', ACTION=C, POSITION=C)"}, ""},
    {{"OPEN (10, STATUS='REPLACE')"},
     "line 1: OPEN with STATUS='REPLACE' needs FILE="},
    {{"OPEN (10, FILE='x', ACTION='RW')"},
     "line 1: ACTION= value 'RW' in OPEN is not one of READ, WRITE, "
     "READWRITE"},
    {{"OPEN (10, FILE='x', POSITION='END')"},
     "line 1: POSITION= value 'END' in OPEN is not one of ASIS, REWIND, "
     "APPEND"},
    {{"OPEN (10, POSITION='APPEND', ACCESS='DIRECT', RECL=4)"},
     "line 1: POSITION= is not allowed with ACCESS='DIRECT'"},
    // gfortran's run time: Conflicting ACCESS and POSITION flags
    {{"OPEN (10, FILE='x', ACCESS='APPEND', POSITION='REWIND')"},
     "line 1: ACCESS='APPEND' conflicts with POSITION='REWIND'"},
    {{"OPEN (10, FILE='x', ACCESS='APPEND', POSITION='APPEND')"}, ""},
    {{"OPEN (10, FILE='x', ACTION=1)"},
     "line 1: ACTION= must be CHARACTER, not INTEGER"},
    {{"OPEN (10, FILE='x', POSITION=2HAB)"},
     "line 1: POSITION= must be CHARACTER, not a Hollerith constant"},
    {{"OPEN (10, FILE='x', ACTION='READ', ACTION='READ')"},
     "line 1: duplicate ACTION= specifier"},
    {{"CHARACTER*5 F", "PARAMETER (F = 'READX')",
      "OPEN (10, FILE='x', ACTION=F)"},
     "line 3: ACTION= value 'READX' in OPEN is not one of READ, WRITE, "
     "READWRITE"},
    {{"CLOSE (10, STATUS='REPLACE')"},
     "line 1: STATUS= value 'REPLACE' in CLOSE is not one of KEEP, DELETE"},
    {{"CLOSE (10, ACTION='READ')"}, "line 1: ACTION= is not allowed in CLOSE"},
    {{"WRITE (10, *, POSITION='APPEND') 1"},
     "line 1: POSITION= is not allowed in WRITE"},
    {{"CHARACTER*9 C", "INQUIRE (10, ACTION=C, POSITION=C)"}, ""},
    {{"INQUIRE (10, ACTION='READ')"},
     "line 1: ACTION= must be a variable, array element or substring"},
    {{"INQUIRE (10, POSITION=I)"},
     "line 1: POSITION= must be CHARACTER, not INTEGER"},
  });
}

// Kept rejected by decision (ADR-030): other Fortran 90 and later
// specifiers and ACCESS='STREAM', all of which gfortran accepts.
TEST_F(ParserIoTest, LaterStandardSpecifiersAreNotSupported) {
  expect_errors({
    {{"OPEN (10, ACCESS='STREAM')"},
     "line 1: ACCESS='STREAM' (Fortran 2003) is not supported in OPEN"},
    {{"OPEN (10, FILE='x', ACCESS='stream ')"},
     "line 1: ACCESS='STREAM' (Fortran 2003) is not supported in OPEN"},
    {{"INQUIRE (IOLENGTH=I) X"},
     "line 1: specifier 'IOLENGTH' (Fortran 90 or later) is not supported "
     "in INQUIRE"},
    {{"WRITE (6, '(I5)', ADVANCE='NO') 1"},
     "line 1: specifier 'ADVANCE' (Fortran 90 or later) is not supported in "
     "WRITE"},
    {{"OPEN (10, FILE='x', PAD='YES')"},
     "line 1: specifier 'PAD' (Fortran 90 or later) is not supported in "
     "OPEN"},
    {{"OPEN (NEWUNIT=N, FILE='x')"},
     "line 1: specifier 'NEWUNIT' (Fortran 90 or later) is not supported in "
     "OPEN"},
    {{"CHARACTER*9 C", "INQUIRE (10, READ=C)"},
     "line 2: specifier 'READ' (Fortran 90 or later) is not supported in "
     "INQUIRE"},
    {{"CHARACTER*9 C", "INQUIRE (10, WRITE=C)"},
     "line 2: specifier 'WRITE' (Fortran 90 or later) is not supported in "
     "INQUIRE"},
    {{"CHARACTER*9 C", "INQUIRE (10, READWRITE=C)"},
     "line 2: specifier 'READWRITE' (Fortran 90 or later) is not supported "
     "in INQUIRE"},
    {{"READ (5, '(DT)') X"},
     "line 1: Fortran 2003 edit descriptor 'DT' is not supported"},
    {{"PRINT '(*(I5))', 1"},
     "line 1: unlimited format repeat '*' (Fortran 2008) is not supported"},
    {{"   10 FORMAT (RZ, F8.2)"},
     "line 1: Fortran 2003 edit descriptor 'RZ' is not supported"},
  });
}

TEST_F(ParserIoTest, Inquire) {
  std::string text = source({"LOGICAL L1, L2, L3",
                             "CHARACTER*20 C1, C2, C3, C4, C5, C6, C7, C8",
                             "INTEGER N1, N2, N3, N4"}) +
      "      INQUIRE (UNIT=10, IOSTAT=N1, ERR=99, EXIST=L1, OPENED=L2,\n"
      "     +  NUMBER=N2, NAMED=L3, NAME=C1, ACCESS=C2, SEQUENTIAL=C3,\n"
      "     +  DIRECT=C4, FORM=C5, FORMATTED=C6, UNFORMATTED=C7, RECL=N3,\n"
      "     +  NEXTREC=N4, BLANK=C8)\n" +
      source({"   99 CONTINUE", "END"});
  mTree = parse(text);
  const IoStmt* q = as<Inquire>(body(*mTree).stmts.at(15));
  EXPECT_EQ(q->specs.size(), 17u);
  EXPECT_EQ(q->spec(IOS::ERR)->target, 99);
  EXPECT_EQ(sexpr(q->spec(IOS::NEXTREC)->value), "N4");
  expect_errors({
    {{"LOGICAL L", "INQUIRE (FILE='x', EXIST=L)"}, ""},
    {{"LOGICAL L", "INQUIRE (10, OPENED=L)", "INQUIRE (10)"}, ""},
    {{"LOGICAL*1 L", "INTEGER*2 K", "INQUIRE (FILE='x', EXIST=L, NUMBER=K)"},
     ""},
    {{"LOGICAL L(2)", "CHARACTER*8 C",
      "INQUIRE (10, OPENED=L(1), NAME=C(1:4))"}, ""},
    {{"LOGICAL L", "INQUIRE (10, FILE='x', OPENED=L)"},
     "line 2: INQUIRE cannot have both FILE= and UNIT="},
    {{"LOGICAL L", "INQUIRE (EXIST=L)"},
     "line 2: INQUIRE needs FILE= or UNIT="},
    {{"INQUIRE (FILE='x', EXIST=I)"},
     "line 1: EXIST= must be LOGICAL, not INTEGER"},
    {{"INQUIRE (FILE='x', EXIST=.TRUE.)"},
     "line 1: EXIST= must be a variable, array element or substring"},
    {{"INQUIRE (FILE='x', NUMBER=X)"},
     "line 1: NUMBER= must be INTEGER, not REAL"},
    {{"INQUIRE (10, NAME=I)"}, "line 1: NAME= must be CHARACTER, not INTEGER"},
    {{"INQUIRE (10, ACCESS='SEQUENTIAL')"},
     "line 1: ACCESS= must be a variable, array element or substring"},
    {{"INQUIRE (10, RECL=N+1)"},
     "line 1: RECL= must be a variable, array element or substring"},
    {{"LOGICAL L", "INQUIRE (FILE=1, EXIST=L)"},
     "line 2: FILE= must be CHARACTER, not INTEGER"},
    {{"CHARACTER*8 C", "INQUIRE (10, STATUS=C)"},
     "line 2: STATUS= is not allowed in INQUIRE"},
    {{"LOGICAL L", "PARAMETER (L=.TRUE.)", "INQUIRE (FILE='x', EXIST=L)"},
     "line 3: PARAMETER 'L' cannot be defined by EXIST="},
    {{"INQUIRE (IOLENGTH=I) X"},
     "line 1: specifier 'IOLENGTH' (Fortran 90 or later) is not supported "
     "in INQUIRE"},
    {{"LOGICAL L", "INQUIRE (*, EXIST=L)"}, "line 2: unexpected '*'"},
    {{"INQUIRE 10"}, "line 1: INQUIRE needs a control list in parentheses"},
  });
}

TEST_F(ParserIoTest, FilePositioning) {
  const CmpStmt& b = parsed_body({
    "REWIND 10", "REWIND IU+1", "BACKSPACE (10)",
    "ENDFILE (UNIT=10, ERR=10, IOSTAT=I)", "END FILE 11",
    "   10 CONTINUE", "END",
  });
  EXPECT_EQ(specs(*as<Rewind>(b.stmts[0])), "UNIT:10");
  EXPECT_EQ(specs(*as<Rewind>(b.stmts[1])), "UNIT:(+ IU 1)");
  EXPECT_EQ(specs(*as<Backspace>(b.stmts[2])), "UNIT:10");
  EXPECT_EQ(specs(*as<Endfile>(b.stmts[3])), "UNIT:10 ERR=10 IOSTAT:I");
  EXPECT_EQ(specs(*as<Endfile>(b.stmts[4])), "UNIT:11");
  expect_errors({
    {{"REWIND"}, "line 1: REWIND needs a unit"},
    {{"REWIND *"}, "line 1: unexpected '*'"},
    {{"REWIND (IU)+1"}, "line 1: unexpected '+'"},
    {{"REWIND 1.0"}, "line 1: UNIT must be an INTEGER expression, not REAL"},
    {{"REWIND (ERR=10)", "   10 CONTINUE"},
     "line 1: REWIND needs a UNIT= specifier"},
    {{"BACKSPACE (10, FMT=*)"}, "line 1: FMT= is not allowed in BACKSPACE"},
    {{"ENDFILE (10, STATUS='KEEP')"},
     "line 1: STATUS= is not allowed in ENDFILE"},
    {{"REWIND (10, 20)"}, "line 1: too many positional specifiers in REWIND"},
  });
}

// ============================================================
// FORMAT statements
// ============================================================

TEST_F(ParserIoTest, FormatStatements) {
  std::string text = source({"WRITE (6, 100) I, X"}) +
      "  100 FORMAT (1H1, 10X, 'ITEM REPORT' / 1X, 4HITEM,\n"
      "     +        2(F1\n"
      "     +0.2, 1X), 30('-'))\n" +
      source({"  200 format (i5, e12.4e2, 1p, g12.4) ! comment", "END"});
  mTree = parse(text);
  const CmpStmt& b = body(*mTree);
  const Format* f = as<Format>(b.stmts.at(1));
  EXPECT_EQ(f->label, 100);
  // continuation lines are joined; a number may continue on the next line
  EXPECT_EQ(f->text,
            "(1H1, 10X, 'ITEM REPORT' / 1X, 4HITEM,2(F10.2, 1X), 30('-'))");
  EXPECT_EQ(format_items_text(f->text, f->items),
            "1H1,10X,'ITEM REPORT',/,1X,4HITEM,2(F10.2,1X),30('-')");
  f = as<Format>(b.stmts.at(2));
  EXPECT_EQ(format_items_text(f->text, f->items), "I5,E12.4E2,1P,G12.4");
  expect_errors({
    {{"FORMAT (I5)"}, "line 1: FORMAT statement without a statement label"},
    {{"  100 FORMAT"}, "line 1: expected '(' after FORMAT"},
    {{"  100 FORMAT I5"}, "line 1: expected '(' after FORMAT"},
    {{"  100 FORMAT (I)"},
     "line 1: nonnegative width required in the format"},
    {{"  100 FORMAT (I5, 2PI3)"},
     "line 1: comma required after a P descriptor in the format"},
    {{"BLOCK DATA B", "  100 FORMAT (I5)"},
     "line 2: FORMAT statement in a BLOCK DATA unit"},
    // FORMAT is not executable and may stand anywhere in the body
    {{"  100 FORMAT (I5)", "IMPLICIT INTEGER (A-Z)"}, ""},
    {{"LOGICAL L", "IF (L) THEN", "  100 FORMAT (I5)", "END IF"}, ""},
    {{"DO 10 I = 1, 2", "  100 FORMAT (I5)", "   10 CONTINUE"}, ""},
    {{"FORMAT = 3"}, ""},
  });
  // gfortran rejects resource/write_2.f's unlabelled FORMAT the same way
  std::string err = error_of(source({
    "SUBROUTINE SUBN()", "WRITE (8,20000,err=500)GET_RCODE(), PNUM, TRADER",
    "FORMAT(3(i2.2,':')'emsg:function: ','return from foo rcode ',i5)",
    "RETURN", "END",
  }));
  EXPECT_EQ(err, "line 3: FORMAT statement without a statement label");
}

// Quoted and Hollerith text continued on the next line takes the blanks
// that pad its line to column 72 (gfortran, ADR-039)
TEST_F(ParserIoTest, FormatTextContinuedAcrossLines) {
  std::string text = source({"PRINT 100", "PRINT 200"}) +
      "  100 FORMAT (1X, '[ABCDE\n"
      "     $FGHIJ]')\n"
      "  200 FORMAT (1X, 5HAB\n"
      "     $, I5)\n" + source({"END"});
  mTree = parse(text);
  const CmpStmt& b = body(*mTree);
  const Format* f = as<Format>(b.stmts.at(2));
  EXPECT_EQ(f->text, "(1X, '[ABCDE" + std::string(47, ' ') + "FGHIJ]')");
  EXPECT_EQ(format_items_text(f->text, f->items),
            "1X,'[ABCDE" + std::string(47, ' ') + "FGHIJ]'");
  f = as<Format>(b.stmts.at(3));
  EXPECT_EQ(format_items_text(f->text, f->items), "1X,5HAB   ,I5");
  // 10H takes ABCDE and 5 pad blanks, FGHIJ) is format text; gfortran:
  // Nonnegative width required in format string
  EXPECT_EQ(error_of(source({"PRINT 100"}) + "  100 FORMAT (10HABCDE\n"
                     "     $FGHIJ)\n" + source({"END"})),
            "line 2: nonnegative width required in the format");
}

// A character constant continued on the next line has the padded length
// gfortran gives it; a Hollerith in DATA or CALL takes it as well
TEST_F(ParserIoTest, ConstantsContinuedAcrossLines) {
  std::string text = source({"CHARACTER*80 C"}) +
      "      PRINT *, '[ABC\n"
      "     $DEF]'\n"
      "      DATA C /60HABCDE\n"
      "     $FGHIJ/\n"
      "      CALL S(10HABC\n"
      "     $)\n" + source({"END"});
  mTree = parse(text);
  const CmpStmt& b = body(*mTree);
  const auto* print = as<Print>(b.stmts.at(1));
  ASSERT_EQ(print->items.size(), 1u);
  EXPECT_EQ(parser_test::expr_type(print->items[0]).size, 60u);
  EXPECT_EQ(error_of(source({"PRINT *, 'ABC", "END"})),
            "line 1: unterminated character constant");
}

TEST_F(ParserIoTest, FormatCannotTerminateDoLoop) {
  expect_errors({
    {{"DO 100 I = 1, 2", "  100 FORMAT (I5)"},
     "line 2: FORMAT statement cannot terminate a DO loop"},
    {{"DO 10 I = 1, 3", "   10 WRITE (6, *) I"}, ""},
    {{"DIMENSION A(3)", "DO 10 I = 1, 3", "   10 READ (5, *) A(I)"}, ""},
  });
}

TEST_F(ParserIoTest, IoInLogicalIfAndKeywordNames) {
  expect_errors({
    {{"LOGICAL L", "IF (L) WRITE (6, *) 'x'", "IF (L) READ (5, *) X",
      "IF (L) PRINT *, 1", "IF (L) REWIND 1", "IF (L) CLOSE (1)"}, ""},
    // I/O keywords stay usable as names
    {{"READ = 1", "WRITE = 2", "PRINT = 3", "OPEN = 4",
      "PRINT *, READ, WRITE, OPEN"}, ""},
    {{"DIMENSION READ(3)", "READ(1) = 2", "READ (5, *) READ"}, ""},
    {{"INTEGER UNIT, ERR, FMT", "UNIT = 5", "READ (UNIT, *) X"}, ""},
    {{"END = 5", "READ (END, *) X"},
     "line 2: UNIT must be an INTEGER expression or a CHARACTER variable, "
     "not REAL"},
  });
}

TEST_F(ParserIoTest, RealisticPrograms) {
  std::string report = source({
    "PROGRAM RD", "INTEGER N, IOS", "REAL A(100)", "N = 0",
    "   10 READ (5, *, END=20, ERR=30, IOSTAT=IOS) X", "N = N + 1",
    "A(N) = X", "GO TO 10", "   20 CONTINUE",
    "PRINT *, 'read', N, 'values', (A(I), I = 1, N)", "STOP",
    "   30 WRITE (*, '(A, I5)') 'error ', IOS", "END",
  });
  EXPECT_EQ(error_of(report), "");
  std::string files = source({
    "PROGRAM FILES", "LOGICAL EX, OP", "INTEGER NUM, IOS",
    "CHARACTER*40 FNAME, ACC", "FNAME = 'data.txt'",
    "INQUIRE (FILE=FNAME, EXIST=EX)", "IF (.NOT. EX) STOP 'no file'",
    "OPEN (UNIT=11, FILE=FNAME, STATUS='OLD', IOSTAT=IOS, ERR=99)",
    "INQUIRE (UNIT=11, OPENED=OP, NUMBER=NUM, ACCESS=ACC, NAME=FNAME)",
    "REWIND 11", "READ (11, '(A)') FNAME", "BACKSPACE (UNIT=11)",
    "ENDFILE 11", "CLOSE (11, STATUS='KEEP')",
    "OPEN (12, STATUS='SCRATCH', FORM='UNFORMATTED', ACCESS='DIRECT')",
    "WRITE (12, REC=1) NUM", "READ (12, REC=1, ERR=99) NUM",
    "CLOSE (UNIT=12, STATUS='DELETE')", "   99 CONTINUE", "END",
  });
  EXPECT_EQ(error_of(files), "");
  std::string internal = source({
    "PROGRAM INT", "CHARACTER*20 BUF, LINES(3)", "INTEGER K", "REAL V",
    "WRITE (BUF, '(I5, F10.3)') 42, 3.5",
    "READ (BUF, '(I5, F10.3)') K, V", "READ (BUF(1:5), *) K",
    "WRITE (LINES, '(A)') 'a', 'b', 'c'", "WRITE (LINES(2), 100) K",
    "  100 FORMAT (I10)", "END",
  });
  EXPECT_EQ(error_of(internal), "");
}

// resource/write_1.f with the functions typed in SUB1: gfortran rejects
// the sample itself for the return type mismatch (resource_test.cpp)
TEST_F(ParserIoTest, WriteOfFunctionResults) {
  auto tu = parse(source({
    "INTEGER*4 FUNCTION GET_PNUM()", "GET_PNUM=567", "RETURN", "END",
    "INTEGER*4 FUNCTION GET_UUID()", "GET_UUID=123", "RETURN", "END",
    "SUBROUTINE SUB1", "INTEGER*4 UUID, PNUM, GET_PNUM, GET_UUID",
    "WRITE (8,*) 'TARIFF ', GET_PNUM(), ' ', GET_UUID()", "RETURN", "END",
  }));
  const IoStmt* w = as<Write>(body(*tu, 2).stmts.at(4));
  EXPECT_EQ(specs(*w), "UNIT:8 FMT:*");
  EXPECT_EQ(items(*w), "'TARIFF ' GET_PNUM() ' ' GET_UUID()");
}

// ============================================================
// Performance and the debug printer
// ============================================================

TEST_F(ParserIoTest, PathologicalIoParsesFast) {
  // a 10001-descriptor FORMAT over 1000 continuation lines
  std::string wide = "  100 FORMAT (I5\n";
  for (int i = 0; i < 1000; ++i)
    wide += "     +,I5,I5,I5,I5,I5,I5,I5,I5,I5,I5\n";
  wide += "     +)\n      END\n";
  // groups nested 1000 deep
  std::string deep = "  100 FORMAT (\n";
  for (int i = 0; i < 50; ++i)
    deep += "     +2(2(2(2(2(2(2(2(2(2(2(2(2(2(2(2(2(2(2(2(\n";
  deep += "     +I5\n";
  for (int i = 0; i < 50; ++i)
    deep += "     +))))))))))))))))))))\n";
  deep += "     +)\n      END\n";
  // 10001-item input and output lists
  std::string list = "      READ (5, *) X\n";
  for (int i = 0; i < 1000; ++i)
    list += "     +,X,X,X,X,X,X,X,X,X,X\n";
  list += "      WRITE (6, *) X\n";
  for (int i = 0; i < 1000; ++i)
    list += "     +,X,X,X,X,X,X,X,X,X,X\n";
  list += "      END\n";
  // implied DOs nested 240 deep (Parser::MAX_NESTING is 256), read and
  // written
  std::string nest;
  for (int i = 0; i < 12; ++i)
    nest += "     +((((((((((((((((((((\n";
  nest += "     +A(I)\n";
  for (int i = 0; i < 240; ++i)
    nest += "     +,I=1,2)\n";
  std::string ido = "      DIMENSION A(2)\n      WRITE (6, *)\n" + nest +
                    "      READ (5, *)\n" + nest + "      END\n";
  // PARAMETERs that double per level, used as a format and a STATUS=
  std::string param = "      CHARACTER*(*) P0, Q0\n"
                      "      PARAMETER (P0 = '(I5)', Q0 = '')\n";
  for (int i = 1; i <= 40; ++i) {
    std::string p = std::to_string(i);
    std::string q = std::to_string(i - 1);
    param += "      CHARACTER*(*) P" + p + ", Q" + p + "\n"
             "      PARAMETER (P" + p + " = P" + q + " // P" + q + ")\n"
             "      PARAMETER (Q" + p + " = Q" + q + " // Q" + q + ")\n";
  }
  param += "      PRINT P40, 1\n      OPEN (1, FILE=Q40)\n";
  // each CHARACTER PARAMETER is folded once, however often it is used
  std::string uses = param;
  for (int i = 0; i < 2000; ++i)
    uses += i % 10 == 0 ? "      WRITE (6, '(' // P10 // 'I5)') X\n"
                        : "      PRINT P14, X\n";
  param += "      END\n";
  uses += "      OPEN (1, FILE='x', STATUS=Q40)\n      END\n";
  EXPECT_LT(parse_seconds(wide), 1.0);
  EXPECT_EQ(as<Format>(body(*mTree).stmts.at(0))->items.size(), 10001u);
  EXPECT_LT(parse_seconds(deep), 1.0);
  EXPECT_EQ(as<Format>(body(*mTree).stmts.at(0))->items.size(), 1001u);
  EXPECT_LT(parse_seconds(list), 1.0);
  EXPECT_EQ(as<Read>(body(*mTree).stmts.at(0))->items.size(), 10001u);
  EXPECT_LT(parse_seconds(ido), 1.0);
  EXPECT_LT(parse_seconds(param), 1.0);
  auto start = std::chrono::steady_clock::now();
  // the empty chain folds to '', which is not a STATUS value
  EXPECT_EQ(error_of(uses), "line 2125: STATUS= value '' in OPEN is not one "
            "of OLD, NEW, SCRATCH, REPLACE, UNKNOWN");
  std::chrono::duration<double> elapsed =
      std::chrono::steady_clock::now() - start;
  EXPECT_LT(elapsed.count(), 2.0);
}

TEST_F(ParserIoTest, DebugPrinterShowsIoNodes) {
  mTree = parse(source({
    "CHARACTER*8 C", "LOGICAL L", "   10 READ (5, 100, END=99, IOSTAT=IOS) I",
    "WRITE (6, '(I5)') (I, I = 1, 3)", "INQUIRE (FILE=C, EXIST=L)",
    "OPEN (1, FILE=C, ACTION='READ', POSITION='ASIS')",
    "  100 FORMAT (I5, 2(F8.2, 1X))", "   99 END",
  }));
  std::string text = printed();
  EXPECT_NE(text.find("Read { label=10 }\n"
                      "        UNIT:\n"
                      "          Lit { type=INTEGER, value=\"5\" }\n"
                      "        FMT=100\n"
                      "        END=99\n"
                      "        IOSTAT:\n"), std::string::npos) << text;
  EXPECT_NE(text.find("format:\n"
                      "          Format { text=\"(I5)\", items=[I5] }\n"
                      "        items:\n"
                      "          ImpliedDo\n"), std::string::npos) << text;
  EXPECT_NE(text.find("Inquire\n        FILE:\n"), std::string::npos);
  EXPECT_NE(text.find("        ACTION:\n"
                      "          Lit { type=CHARACTER*4, value=\"'READ'\" }\n"
                      "        POSITION:\n"), std::string::npos) << text;
  EXPECT_NE(text.find("Format { text=\"(I5, 2(F8.2, 1X))\", "
                      "items=[I5,2(F8.2,1X)], label=100 }"),
            std::string::npos) << text;
}

} // namespace f77i
