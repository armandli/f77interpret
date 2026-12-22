#include <parser.h>

#include <cassert>
#include <cctype>

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <utility>

#include <exception.h>

namespace f77i {

namespace {

// F77 has no reserved words: every keyword token can also be a name.
bool is_name(TT type) {
  return type == TT::IDENTIFIER or
         (type >= TT::INTEGER and type <= TT::PRECISION);
}

bool is_type_keyword(TT type) {
  switch (type) {
  case TT::INTEGER: case TT::REAL: case TT::DBLPREC: case TT::COMPLEX:
  case TT::LOGICAL: case TT::CHARACTER:
    return true;

  default:
    return false;
  }
}

bool is_numeric(TY type) {
  return type == TY::INTEGER or type == TY::REAL or type == TY::DOUBLE or
         type == TY::COMPLEX;
}

bool is_real(TY type) { return type == TY::REAL or type == TY::DOUBLE; }

// INTEGER < REAL < DOUBLE < COMPLEX, keeping kinds as gfortran does: the same
// type takes the larger kind, INTEGER*n yields to the floating operand,
// REAL/DOUBLE compare by byte size (REAL*16 + DOUBLE is REAL*16), and COMPLEX
// is at least twice the real operand's size (COMPLEX + DOUBLE is COMPLEX*16).
// Type checking of non-numeric operands is left to the interpreter, the
// result is then UNKNOWN.
FunType arith_type(FunType left, FunType right) {
  if (not is_numeric(left.type) or not is_numeric(right.type))
    return FunType(TY::UNKNOWN);
  if (left.type == right.type)
    return FunType(left.type, s::max(left.size, right.size));
  if (left.type == TY::COMPLEX or right.type == TY::COMPLEX) {
    FunType cplx = left.type == TY::COMPLEX ? left : right;
    FunType other = left.type == TY::COMPLEX ? right : left;
    s::size_t size = cplx.size;
    if (is_real(other.type)) size = s::max(size, 2 * other.size);
    return FunType(TY::COMPLEX, size);
  }
  if (left.type == TY::INTEGER) return right;
  if (right.type == TY::INTEGER) return left;
  s::size_t size = s::max(left.size, right.size);
  return size == default_size(TY::DOUBLE)
      ? FunType(TY::DOUBLE) : FunType(TY::REAL, size);
}

// .AND. etc. on two INTEGERs is the common bitwise extension (g77).
FunType logical_type(FunType left, FunType right) {
  if (left.type == TY::INTEGER and right.type == TY::INTEGER)
    return FunType(TY::INTEGER, s::max(left.size, right.size));
  return FunType(TY::LOGICAL);
}

FunType concat_type(FunType left, FunType right) {
  if (left.type != TY::CHARACTER or right.type != TY::CHARACTER)
    return FunType(TY::UNKNOWN);
  if (left.varlen or right.varlen)
    return FunType(TY::CHARACTER, VT::VARLEN);
  return FunType(TY::CHARACTER, left.size + right.size);
}

FunType sign_type(FunType operand) {
  return is_numeric(operand.type) ? operand : FunType(TY::UNKNOWN);
}

// numeric or LOGICAL type*len for the kinds gfortran supports, else nullopt.
// REAL*8 is DOUBLE PRECISION; COMPLEX*16 stays COMPLEX of size 16, there is
// no DOUBLE COMPLEX type yet.
s::optional<FunType> sized_type(TY type, s::size_t len) {
  bool valid = false;
  switch (type) {
  case TY::INTEGER: case TY::LOGICAL:
    valid = len == 1 or len == 2 or len == 4 or len == 8;

  break; case TY::REAL:
    valid = len == 4 or len == 8 or len == 16;

  break; case TY::COMPLEX:
    valid = len == 8 or len == 16 or len == 32;

  break; default:
    valid = false;
  }
  if (not valid) return s::nullopt;
  if (type == TY::REAL and len == 8) return FunType(TY::DOUBLE);
  return FunType(type, len);
}

const char* type_keyword(TY type) {
  switch (type) {
  case TY::INTEGER: return "INTEGER";
  case TY::REAL:    return "REAL";
  case TY::COMPLEX: return "COMPLEX";
  case TY::LOGICAL: return "LOGICAL";
  default:          return "type";
  }
}

// Executable statements end the statement-function part of a unit; the set
// includes keywords later slices implement so the rule stays in one place.
bool is_executable_keyword(TT type) {
  switch (type) {
  case TT::IF: case TT::ELSE: case TT::ELSEIF: case TT::ENDIF: case TT::DO:
  case TT::ENDDO: case TT::CONTINUE: case TT::GOTO: case TT::STOP:
  case TT::PAUSE: case TT::CALL: case TT::RETURN: case TT::READ:
  case TT::WRITE: case TT::PRINT: case TT::OPEN: case TT::CLOSE:
  case TT::INQUIRE: case TT::REWIND: case TT::BACKSPACE: case TT::ENDFILE:
  case TT::ASSIGN:
    return true;

  default:
    return false;
  }
}

// Intrinsics whose result type does not depend on the argument types (F77
// table 5). Generic ones (ABS, SQRT, MAX, MOD, ...) are kanban item
// parser-intrinsic-types.
s::optional<FunType> intrinsic_type(s::string_view name) {
  static const umap<s::string, TY> types = {
    {"INT", TY::INTEGER}, {"IFIX", TY::INTEGER}, {"IDINT", TY::INTEGER},
    {"NINT", TY::INTEGER}, {"IDNINT", TY::INTEGER}, {"ICHAR", TY::INTEGER},
    {"LEN", TY::INTEGER}, {"INDEX", TY::INTEGER}, {"IABS", TY::INTEGER},
    {"ISIGN", TY::INTEGER}, {"IDIM", TY::INTEGER}, {"MAX0", TY::INTEGER},
    {"MIN0", TY::INTEGER}, {"MAX1", TY::INTEGER}, {"MIN1", TY::INTEGER},
    {"REAL", TY::REAL}, {"FLOAT", TY::REAL}, {"SNGL", TY::REAL},
    {"AMAX0", TY::REAL}, {"AMIN0", TY::REAL}, {"AMAX1", TY::REAL},
    {"AMIN1", TY::REAL}, {"ALOG", TY::REAL}, {"ALOG10", TY::REAL},
    {"AMOD", TY::REAL}, {"CABS", TY::REAL}, {"AIMAG", TY::REAL},
    {"DBLE", TY::DOUBLE}, {"DPROD", TY::DOUBLE}, {"DABS", TY::DOUBLE},
    {"DSQRT", TY::DOUBLE}, {"DEXP", TY::DOUBLE}, {"DLOG", TY::DOUBLE},
    {"DLOG10", TY::DOUBLE}, {"DSIN", TY::DOUBLE}, {"DCOS", TY::DOUBLE},
    {"DTAN", TY::DOUBLE}, {"DASIN", TY::DOUBLE}, {"DACOS", TY::DOUBLE},
    {"DATAN", TY::DOUBLE}, {"DATAN2", TY::DOUBLE}, {"DSINH", TY::DOUBLE},
    {"DCOSH", TY::DOUBLE}, {"DTANH", TY::DOUBLE}, {"DMOD", TY::DOUBLE},
    {"DSIGN", TY::DOUBLE}, {"DDIM", TY::DOUBLE}, {"DINT", TY::DOUBLE},
    {"DNINT", TY::DOUBLE}, {"DMAX1", TY::DOUBLE}, {"DMIN1", TY::DOUBLE},
    {"CMPLX", TY::COMPLEX}, {"CONJG", TY::COMPLEX}, {"CSQRT", TY::COMPLEX},
    {"CEXP", TY::COMPLEX}, {"CLOG", TY::COMPLEX}, {"CSIN", TY::COMPLEX},
    {"CCOS", TY::COMPLEX},
    {"CHAR", TY::CHARACTER},
    {"LGE", TY::LOGICAL}, {"LGT", TY::LOGICAL}, {"LLE", TY::LOGICAL},
    {"LLT", TY::LOGICAL},
  };
  auto it = types.find(SymbolTable::key(name));
  if (it == types.end()) return s::nullopt;
  return FunType(it->second);
}

s::optional<BOP> relational_op(TT type) {
  switch (type) {
  case TT::EQ: return BOP::EQ;
  case TT::NE: return BOP::NE;
  case TT::LT: return BOP::LT;
  case TT::LE: return BOP::LE;
  case TT::GT: return BOP::GT;
  case TT::GE: return BOP::GE;
  default:     return s::nullopt;
  }
}

// Length of a quoted character constant: quotes stripped, a doubled quote
// counts once.
s::size_t char_literal_length(s::string_view text) {
  if (text.size() < 2) return 0;
  char quote = text.front();
  s::size_t len = 0;
  for (s::size_t i = 1; i + 1 < text.size(); ++i) {
    if (text[i] == quote) ++i;
    ++len;
  }
  return len;
}

// Value of the leading digit run: a length, or the n of an nH constant.
s::size_t leading_number(s::string_view text) {
  s::size_t n = 0;
  for (char c : text) {
    if (not s::isdigit(static_cast<unsigned char>(c))) break;
    n = n * 10 + static_cast<s::size_t>(c - '0');
  }
  return n;
}

bool starts_with_do_label(s::string_view name) {
  return name.size() > 2 and
         s::toupper(static_cast<unsigned char>(name[0])) == 'D' and
         s::toupper(static_cast<unsigned char>(name[1])) == 'O' and
         s::isdigit(static_cast<unsigned char>(name[2]));
}

void append(s::vector<ASTNode*>& list, s::unique_ptr<ASTNode> node) {
  list.push_back(node.get());
  node.release();
}

s::vector<ASTNode*> release_all(s::vector<s::unique_ptr<ASTNode>> nodes) {
  s::vector<ASTNode*> raw;
  raw.reserve(nodes.size());
  for (s::unique_ptr<ASTNode>& node : nodes)
    raw.push_back(node.release());
  return raw;
}

Expr make_binary(BOP op, Expr left, Expr right, FunType type) {
  auto node = s::make_unique<BinaryOp>(
      op, left.node.get(), right.node.get(), type);
  left.node.release();
  right.node.release();
  return Expr{s::move(node), type};
}

Expr make_unary(UOP op, Expr operand, FunType type) {
  auto node = s::make_unique<UnaryOp>(op, operand.node.get(), type);
  operand.node.release();
  return Expr{s::move(node), type};
}

Expr make_var(s::string_view name, FunType type) {
  return Expr{s::make_unique<Var>(name, type), type};
}

} // namespace

Parser::Parser(const s::vector<Token>& tokens)
  : mTokens(tokens),
    mSymbols(nullptr),
    mPos(0),
    mEnd(0),
    mEof(TT::END_OF_FILE,
         tokens.empty() ? 0 : tokens.back().lno,
         tokens.empty() ? 0 : tokens.back().llno,
         s::string_view{}),
    mLabel(kInvalidLabel),
    mExecutable(false) {}

s::unique_ptr<TransUnit> Parser::parse() {
  mPos = 0;
  auto root = s::make_unique<TransUnit>();
  bool main_seen = false;
  while (next_statement()) {
    const Token& first = peek();
    s::unique_ptr<ASTNode> unit = parse_unit();
    if (dynamic_cast<Prog*>(unit.get()) != nullptr) {
      if (main_seen) error(first, "a second main program");
      main_seen = true;
    }
    append(root->units, s::move(unit));
  }
  return root;
}

// ------------------------------------------------------------------
// token access and errors
// ------------------------------------------------------------------

s::string_view Parser::expect_name(s::string_view what) {
  if (mPos >= mEnd or not is_name(peek().type))
    error(peek(), "expected " + s::string(what) + ", found " +
          (mPos < mEnd ? "'" + s::string(peek().value) + "'"
                       : s::string("end of statement")));
  return tok(mPos++).value;
}

// ------------------------------------------------------------------
// statement framing
// ------------------------------------------------------------------

// Skips empty statements and frames the next one; false at end of file.
bool Parser::next_statement() {
  while (tok(mPos).type == TT::NEWLINE)
    ++mPos;
  if (tok(mPos).type == TT::END_OF_FILE) return false;
  begin_statement();
  return true;
}

void Parser::begin_statement() {
  mLabel = kInvalidLabel;
  const Token& first = tok(mPos);
  if (first.type == TT::LABEL) {
    mLabel = parse_label(first);
    ++mPos;
  }
  mEnd = mPos;
  while (tok(mEnd).type != TT::NEWLINE and tok(mEnd).type != TT::END_OF_FILE)
    ++mEnd;
  if (mPos == mEnd and mLabel != kInvalidLabel)
    error(first, "statement label " + s::string(first.value) +
          " without a statement");
}

// Blanks in the label field are insignificant (F77 3.4).
int Parser::parse_label(const Token& t) const {
  int value = 0;
  int digits = 0;
  for (char c : t.value) {
    if (c == ' ' or c == '\t') continue;
    if (not s::isdigit(static_cast<unsigned char>(c)))
      error(t, "invalid statement label '" + s::string(t.value) + "'");
    value = value * 10 + (c - '0');
    ++digits;
  }
  if (digits == 0 or digits > 5 or value == 0)
    error(t, "invalid statement label '" + s::string(t.value) + "'");
  return value;
}

// F77 has no reserved words, so the statement shape decides: a name followed
// by up to two parenthesized groups and '=' is an assignment (IF(I) = 1,
// REAL = 2.0); DO with a top-level ',' after its '=' is a DO loop.
Parser::StmtKind Parser::classify() const {
  if (is_name(peek().type)) {
    s::size_t i = mPos + 1;
    for (int group = 0; group < 2 and tok(i).type == TT::LPAREN; ++group)
      i = matching_paren(i) + 1;
    if (i < mEnd and tok(i).type == TT::EQUALS) return StmtKind::ASSIGNMENT;
  }
  if (peek().type == TT::DO) {
    for (s::size_t i = mPos; i < mEnd; ++i)
      if (tok(i).type == TT::EQUALS)
        return has_top_level(TT::COMMA, i + 1)
            ? StmtKind::DO_LOOP : StmtKind::KEYWORD;
  }
  return StmtKind::KEYWORD;
}

// ------------------------------------------------------------------
// program units
// ------------------------------------------------------------------

s::unique_ptr<ASTNode> Parser::parse_unit() {
  mExecutable = false;
  if (classify() == StmtKind::KEYWORD) {
    switch (peek().type) {
    case TT::PROGRAM:
      return parse_program();

    case TT::SUBROUTINE:
      return parse_subroutine();

    case TT::FUNCTION:
      return parse_function();

    case TT::BLOCKDATA:
      return parse_block_data();

    default:
      if (is_function_header()) return parse_function();
    }
  }
  return parse_implicit_main();
}

s::unique_ptr<ASTNode> Parser::parse_program() {
  int label = mLabel;
  ++mPos;
  s::string_view name = expect_name("program name");
  end_statement();
  SymbolTable table;
  mSymbols = &table;
  CmpStmt body;
  parse_body(body, true);
  auto node = s::make_unique<Prog>(name, s::move(body), label);
  node->symbols = s::move(table);
  mSymbols = nullptr;
  return node;
}

s::unique_ptr<ASTNode> Parser::parse_implicit_main() {
  SymbolTable table;
  mSymbols = &table;
  CmpStmt body;
  parse_body(body, false);
  auto node = s::make_unique<Prog>(s::string_view{}, s::move(body));
  node->symbols = s::move(table);
  mSymbols = nullptr;
  return node;
}

s::unique_ptr<ASTNode> Parser::parse_subroutine() {
  int label = mLabel;
  ++mPos;
  s::string_view name = expect_name("subroutine name");
  s::vector<s::string_view> params;
  if (at(TT::LPAREN)) params = parse_dummy_args();
  end_statement();
  SymbolTable table;
  mSymbols = &table;
  CmpStmt body;
  parse_body(body, true);
  auto node = s::make_unique<Sub>(name, s::move(params), s::move(body), label);
  node->symbols = s::move(table);
  mSymbols = nullptr;
  return node;
}

s::unique_ptr<ASTNode> Parser::parse_function() {
  int label = mLabel;
  s::optional<FunType> prefix;
  if (is_type_keyword(peek().type)) prefix = parse_type_spec();
  expect(TT::FUNCTION, "FUNCTION");
  s::string_view name = expect_name("function name");
  if (not at(TT::LPAREN))
    error(peek(), "FUNCTION '" + s::string(name) +
          "' requires an argument list");
  s::vector<s::string_view> params = parse_dummy_args();
  end_statement();
  SymbolTable table;
  mSymbols = &table;
  if (prefix) {
    Symbol& sym = table.declare(name);
    sym.type = *prefix;
    sym.typed = true;
  }
  CmpStmt body;
  parse_body(body, true);
  // the result type may also come from a type statement in the body
  FunType rtype = table.type_of(name);
  auto node = s::make_unique<Function>(
      name, s::move(params), rtype, s::move(body), label);
  node->symbols = s::move(table);
  mSymbols = nullptr;
  return node;
}

s::unique_ptr<ASTNode> Parser::parse_block_data() {
  int label = mLabel;
  ++mPos;
  s::string_view name;
  if (mPos < mEnd) name = expect_name("block data name");
  end_statement();
  SymbolTable table;
  mSymbols = &table;
  CmpStmt body;
  parse_body(body, true);
  auto node = s::make_unique<BlockData>(name, s::move(body), label);
  node->symbols = s::move(table);
  mSymbols = nullptr;
  return node;
}

// Statements up to and including END. header: the current statement was a
// unit header, already consumed.
void Parser::parse_body(CmpStmt& body, bool header) {
  if (header and not next_statement()) error(peek(), "missing END statement");
  while (true) {
    if (at(TT::END) and mPos + 1 == mEnd) {
      // a labelled END may be a branch target
      if (mLabel != kInvalidLabel)
        append(body.stmts, s::make_unique<Continue>(mLabel));
      ++mPos;
      end_statement();
      return;
    }
    parse_statement(body);
    end_statement();
    if (not next_statement()) error(peek(), "missing END statement");
  }
}

s::vector<s::string_view> Parser::parse_dummy_args() {
  s::vector<s::string_view> params;
  expect(TT::LPAREN, "'('");
  if (accept(TT::RPAREN)) return params;
  do {
    if (at(TT::STAR))
      error(peek(), "unsupported alternate return dummy argument '*'");
    params.push_back(expect_name("dummy argument name"));
  } while (accept(TT::COMMA));
  expect(TT::RPAREN, "')'");
  return params;
}

// type [*len] FUNCTION name
bool Parser::is_function_header() const {
  if (not is_type_keyword(peek().type)) return false;
  s::size_t i = mPos + 1;
  if (tok(i).type == TT::STAR) {
    ++i;
    if (tok(i).type == TT::LPAREN) i = matching_paren(i);
    ++i;
  }
  return i + 1 < mEnd and tok(i).type == TT::FUNCTION and
         is_name(tok(i + 1).type);
}

// ------------------------------------------------------------------
// statements
// ------------------------------------------------------------------

// A type statement may declare several entities and appends its own Decl
// nodes; every other statement yields one node.
void Parser::parse_statement(CmpStmt& body) {
  s::unique_ptr<ASTNode> node;
  bool executable = false;
  switch (classify()) {
  case StmtKind::ASSIGNMENT:
    node = parse_assignment();
    executable = dynamic_cast<StmtFunc*>(node.get()) == nullptr;

  break; case StmtKind::DO_LOOP:
    unsupported(peek());

  break; case StmtKind::KEYWORD:
    if (is_type_keyword(peek().type)) {
      parse_type_decl(body);
      return;
    }
    executable = is_executable_keyword(peek().type);
    node = parse_keyword_statement();

  break; default:
    assert(false); // should never get here
  }
  append(body.stmts, s::move(node));
  if (executable) mExecutable = true;
}

// Dispatch on the leading keyword; later slices add their statements here.
s::unique_ptr<ASTNode> Parser::parse_keyword_statement() {
  const Token& first = peek();
  switch (first.type) {
  case TT::PROGRAM: case TT::SUBROUTINE: case TT::FUNCTION:
  case TT::BLOCKDATA:
    error(first, s::string(first.value) +
          " statement inside a program unit (missing END?)");

  case TT::CALL:
    return parse_call();

  case TT::RETURN:
    return parse_return();

  case TT::CONTINUE:
    return parse_continue();

  case TT::STOP:
    return parse_stop();

  case TT::DO:
    if (has_top_level(TT::EQUALS, mPos))
      error(first, "DO statement needs a ',' after the initial value "
            "(blank-insensitive assignment to a DO... variable is not "
            "supported)");
    unsupported(first);

  case TT::IDENTIFIER:
    error(first, "unrecognized statement starting with '" +
          s::string(first.value) + "'");

  default:
    if (not is_name(first.type)) unexpected(first);
    unsupported(first);
  }
}

Parser::NameInfo Parser::resolve(s::string_view name) const {
  auto sym = mSymbols->find(name);
  bool typed = sym and sym->get().typed;
  bool array = sym and sym->get().is_array();
  bool stmt_func = sym and sym->get().stmt_func;
  return NameInfo{mSymbols->type_of(name, sym), array, typed, stmt_func};
}

// Assignment or, for NAME(...) = with NAME not an array before the first
// executable statement, a statement function definition.
s::unique_ptr<ASTNode> Parser::parse_assignment() {
  const Token& start = peek();
  s::string_view name = start.value;
  ++mPos;
  NameInfo info = resolve(name);
  Expr target = make_var(name, info.type);
  if (at(TT::LPAREN)) {
    if (info.is_array) {
      target = parse_array_element(name, info.type);
      if (at(TT::LPAREN)) target = parse_substring(s::move(target));
    } else if (group_has_colon(mPos)) {
      target = parse_substring(s::move(target));
    } else if (not mExecutable) {
      return parse_stmt_func(name, info.type);
    } else {
      error(start, "'" + s::string(name) + "' is not an array (statement "
            "function definition after an executable statement)");
    }
  }
  expect(TT::EQUALS, "'='");
  Expr value = parse_expr();
  if (at(TT::COMMA) and starts_with_do_label(name))
    error(peek(), "blank-insensitive DO statement '" + s::string(name) +
          " = ...' is not supported; write DO label var = ...");
  auto node = s::make_unique<Assign>(
      target.node.get(), value.node.get(), mLabel);
  target.node.release();
  value.node.release();
  return node;
}

// name ( [dummy {, dummy}] ) = expr, at the '('.
s::unique_ptr<ASTNode> Parser::parse_stmt_func(
    s::string_view name,
    FunType type)
{
  s::vector<s::string_view> params = parse_dummy_args();
  expect(TT::EQUALS, "'='");
  Expr value = parse_expr();
  auto node = s::make_unique<StmtFunc>(
      name, s::move(params), value.node.get(), type, mLabel);
  value.node.release();
  // later references must not take an intrinsic's type (CHAR(X) = X + 1.0)
  mSymbols->declare(name).stmt_func = true;
  return node;
}

// Minimal slice-A form: type[*len[,]] name[(dims)][*len] {, ...}.
void Parser::parse_type_decl(CmpStmt& body) {
  const Token& first = peek();
  if (is_function_header())
    error(first, "FUNCTION statement inside a program unit (missing END?)");
  FunType base = parse_type_spec();
  // only CHARACTER*len may be followed by a comma (F77 8.4.2)
  if (base.type == TY::CHARACTER and tok(mPos - 1).type != TT::CHARACTER)
    accept(TT::COMMA);
  int label = mLabel;
  do {
    const Token& name_tok = peek();
    s::string_view name = expect_name("variable name");
    s::unique_ptr<IndexList> dims;
    if (at(TT::LPAREN)) dims = parse_dim_list();
    FunType type = base;
    if (accept(TT::STAR)) type = parse_length(base.type);
    Symbol& sym = mSymbols->declare(name);
    if (sym.typed)
      error(name_tok, "'" + s::string(name) + "' already has a type");
    if (dims and sym.is_array())
      error(name_tok, "'" + s::string(name) + "' is already dimensioned");
    sym.type = type;
    sym.typed = true;
    if (dims) sym.dims = &dims->indexes;
    auto decl = s::make_unique<Decl>(type, name, dims.get(), label);
    dims.release();
    append(body.stmts, s::move(decl));
    label = kInvalidLabel;
  } while (accept(TT::COMMA));
}

FunType Parser::parse_type_spec() {
  const Token& t = peek();
  TY type = TY::UNKNOWN;
  switch (t.type) {
  case TT::INTEGER:
    type = TY::INTEGER;

  break; case TT::REAL:
    type = TY::REAL;

  break; case TT::DBLPREC:
    type = TY::DOUBLE;

  break; case TT::COMPLEX:
    type = TY::COMPLEX;

  break; case TT::LOGICAL:
    type = TY::LOGICAL;

  break; case TT::CHARACTER:
    type = TY::CHARACTER;

  break; default:
    error(t, "expected a type, found '" + s::string(t.value) + "'");
  }
  ++mPos;
  if (t.type == TT::DBLPREC and at(TT::STAR))
    error(peek(), "length not allowed for DOUBLE PRECISION");
  if (accept(TT::STAR)) return parse_length(type);
  return FunType(type);
}

// After '*': n, (n), or (*) for CHARACTER.
FunType Parser::parse_length(TY type) {
  const Token& t = peek();
  s::size_t len = 0;
  if (at(TT::INT_LITERAL)) {
    len = leading_number(t.value);
    ++mPos;
  } else if (at(TT::LPAREN)) {
    ++mPos;
    if (type == TY::CHARACTER and accept(TT::STAR)) {
      expect(TT::RPAREN, "')'");
      return FunType(TY::CHARACTER, VT::VARLEN);
    }
    if (not at(TT::INT_LITERAL) or tok(mPos + 1).type != TT::RPAREN)
      error(t, "unsupported length specification");
    len = leading_number(peek().value);
    mPos += 2;
  } else {
    error(t, "expected a length after '*'");
  }
  if (len == 0) error(t, "length must be positive");
  if (type == TY::CHARACTER) return FunType(TY::CHARACTER, len);
  s::optional<FunType> sized = sized_type(type, len);
  if (not sized)
    error(t, "unsupported kind " + s::string(type_keyword(type)) + "*" +
          s::to_string(len));
  return *sized;
}

// ( dim {, dim} ) with dim an expression or '*'; lower:upper is slice B.
s::unique_ptr<IndexList> Parser::parse_dim_list() {
  expect(TT::LPAREN, "'('");
  s::vector<s::unique_ptr<ASTNode>> dims;
  do {
    if (at(TT::STAR) and (tok(mPos + 1).type == TT::RPAREN or
                          tok(mPos + 1).type == TT::COMMA)) {
      dims.push_back(s::make_unique<Star>());
      ++mPos;
    } else {
      dims.push_back(parse_expr().node);
    }
    if (at(TT::COLON))
      error(peek(), "unsupported array bounds 'lower:upper'");
  } while (accept(TT::COMMA));
  expect(TT::RPAREN, "')'");
  return s::make_unique<IndexList>(release_all(s::move(dims)));
}

s::unique_ptr<ASTNode> Parser::parse_call() {
  ++mPos;
  s::string_view name = expect_name("subroutine name");
  s::vector<s::unique_ptr<ASTNode>> args;
  if (at(TT::LPAREN)) args = parse_arg_list();
  return s::make_unique<Call>(
      name, release_all(s::move(args)), FunType(TY::VOID), mLabel);
}

s::unique_ptr<ASTNode> Parser::parse_return() {
  ++mPos;
  s::unique_ptr<ASTNode> value;
  if (mPos < mEnd) value = parse_expr().node;
  auto node = s::make_unique<Return>(value.get(), mLabel);
  value.release();
  return node;
}

// STOP [digits | 'message']
s::unique_ptr<ASTNode> Parser::parse_stop() {
  ++mPos;
  s::unique_ptr<ASTNode> message;
  if (at(TT::INT_LITERAL) or at(TT::CHR_LITERAL))
    message = parse_literal().node;
  else if (mPos < mEnd)
    unexpected(peek());
  auto node = s::make_unique<Stop>(message.get(), mLabel);
  message.release();
  return node;
}

// ------------------------------------------------------------------
// expressions, lowest precedence first:
// .EQV./.NEQV. < .OR. < .AND. < .NOT. < relational < // < + - < * / < **
// ------------------------------------------------------------------

Expr Parser::parse_expr() {
  Expr left = parse_or();
  while (at(TT::EQV) or at(TT::NEQV)) {
    BOP op = at(TT::EQV) ? BOP::EQV : BOP::NEQV;
    ++mPos;
    Expr right = parse_or();
    FunType type = logical_type(left.type, right.type);
    left = make_binary(op, s::move(left), s::move(right), type);
  }
  return left;
}

Expr Parser::parse_or() {
  Expr left = parse_and();
  while (accept(TT::OR)) {
    Expr right = parse_and();
    FunType type = logical_type(left.type, right.type);
    left = make_binary(BOP::OR, s::move(left), s::move(right), type);
  }
  return left;
}

Expr Parser::parse_and() {
  Expr left = parse_not();
  while (accept(TT::AND)) {
    Expr right = parse_not();
    FunType type = logical_type(left.type, right.type);
    left = make_binary(BOP::AND, s::move(left), s::move(right), type);
  }
  return left;
}

// .NOT. does not repeat (F77 l-factor; gfortran rejects .NOT. .NOT. A).
Expr Parser::parse_not() {
  if (not accept(TT::NOT)) return parse_relational();
  Expr operand = parse_relational();
  FunType type = logical_type(operand.type, operand.type);
  return make_unary(UOP::NOT, s::move(operand), type);
}

// Relational operators do not associate: A .LT. B .LT. C is an error.
Expr Parser::parse_relational() {
  Expr left = parse_concat();
  s::optional<BOP> op =
      mPos < mEnd ? relational_op(peek().type) : s::nullopt;
  if (not op) return left;
  ++mPos;
  Expr right = parse_concat();
  left = make_binary(
      *op, s::move(left), s::move(right), FunType(TY::LOGICAL));
  if (mPos < mEnd and relational_op(peek().type))
    error(peek(), "relational operators do not associate; use parentheses");
  return left;
}

Expr Parser::parse_concat() {
  Expr left = parse_additive();
  while (accept(TT::DSLASH)) {
    Expr right = parse_additive();
    FunType type = concat_type(left.type, right.type);
    left = make_binary(BOP::CAT, s::move(left), s::move(right), type);
  }
  return left;
}

Expr Parser::parse_additive() {
  Expr left = parse_signed_term();
  while (at(TT::PLUS) or at(TT::MINUS)) {
    BOP op = at(TT::PLUS) ? BOP::ADD : BOP::SUB;
    ++mPos;
    Expr right = parse_signed_term();
    FunType type = arith_type(left.type, right.type);
    left = make_binary(op, s::move(left), s::move(right), type);
  }
  return left;
}

// A leading sign applies to the whole term, so -2**2 is -(2**2) and -A*B is
// -(A*B). A sign after a binary + or - (A - -B) is a gfortran extension.
Expr Parser::parse_signed_term() {
  if (not at(TT::PLUS) and not at(TT::MINUS)) return parse_term();
  UOP op = at(TT::PLUS) ? UOP::POS : UOP::NEG;
  ++mPos;
  Expr operand = parse_term();
  FunType type = sign_type(operand.type);
  return make_unary(op, s::move(operand), type);
}

Expr Parser::parse_term() {
  Expr left = parse_factor();
  while (at(TT::STAR) or at(TT::SLASH)) {
    BOP op = at(TT::STAR) ? BOP::MUL : BOP::DIV;
    ++mPos;
    Expr right = parse_operand_after_op();
    FunType type = arith_type(left.type, right.type);
    left = make_binary(op, s::move(left), s::move(right), type);
  }
  return left;
}

// A factor, or a signed factor as the extension gfortran accepts after * / **:
// A**-B**C is A**(-(B**C)), A/-B/C is (A/(-B))/C.
Expr Parser::parse_operand_after_op() {
  if (not at(TT::PLUS) and not at(TT::MINUS)) return parse_factor();
  UOP op = at(TT::PLUS) ? UOP::POS : UOP::NEG;
  ++mPos;
  Expr operand = parse_factor();
  FunType type = sign_type(operand.type);
  return make_unary(op, s::move(operand), type);
}

// ** is right associative.
Expr Parser::parse_factor() {
  Expr base = parse_primary();
  if (not accept(TT::DSTAR)) return base;
  Expr exponent = parse_operand_after_op();
  FunType type = arith_type(base.type, exponent.type);
  return make_binary(BOP::POW, s::move(base), s::move(exponent), type);
}

Expr Parser::parse_primary() {
  if (mPos >= mEnd) unexpected(peek());
  switch (peek().type) {
  case TT::INT_LITERAL: case TT::RL_LITERAL: case TT::DBL_LITERAL:
  case TT::CMPX_LITERAL: case TT::CHR_LITERAL: case TT::HOLLERITH:
  case TT::TRUE: case TT::FALSE:
    return parse_literal();

  case TT::LPAREN: {
    ++mPos;
    Expr inner = parse_expr();
    expect(TT::RPAREN, "')'");
    return inner;
  }

  default:
    if (is_name(peek().type)) return parse_name_ref();
    unexpected(peek());
  }
}

Expr Parser::parse_literal() {
  const Token& t = peek();
  FunType type(TY::UNKNOWN);
  switch (t.type) {
  case TT::INT_LITERAL:
    type = FunType(TY::INTEGER);

  break; case TT::RL_LITERAL:
    type = FunType(TY::REAL);

  break; case TT::DBL_LITERAL:
    type = FunType(TY::DOUBLE);

  break; case TT::CMPX_LITERAL:
    type = FunType(TY::COMPLEX);

  break; case TT::CHR_LITERAL:
    type = FunType(TY::CHARACTER, char_literal_length(t.value));

  break; case TT::HOLLERITH:
    type = FunType(TY::CHARACTER, leading_number(t.value));

  break; case TT::TRUE: case TT::FALSE:
    type = FunType(TY::LOGICAL);

  break; default:
    unexpected(t);
  }
  ++mPos;
  return Expr{s::make_unique<Lit>(type, t.value), type};
}

// NAME is an array element if NAME is a declared array, a substring if its
// parenthesized group holds a top-level ':', otherwise a function reference.
Expr Parser::parse_name_ref() {
  s::string_view name = peek().value;
  ++mPos;
  NameInfo info = resolve(name);
  FunType type = info.type;
  if (not at(TT::LPAREN)) return make_var(name, type);
  if (info.is_array) {
    Expr element = parse_array_element(name, type);
    if (at(TT::LPAREN) and group_has_colon(mPos))
      return parse_substring(s::move(element));
    return element;
  }
  if (group_has_colon(mPos)) return parse_substring(make_var(name, type));
  // an undeclared name may be a type-fixed intrinsic (DBLE, CHAR, ...)
  if (not info.typed and not info.stmt_func)
    type = intrinsic_type(name).value_or(type);
  s::vector<ASTNode*> args = release_all(parse_arg_list());
  return Expr{s::make_unique<Call>(name, s::move(args), type), type};
}

Expr Parser::parse_array_element(s::string_view name, FunType type) {
  expect(TT::LPAREN, "'('");
  s::vector<s::unique_ptr<ASTNode>> indexes;
  do {
    indexes.push_back(parse_expr().node);
  } while (accept(TT::COMMA));
  expect(TT::RPAREN, "')'");
  auto var = s::make_unique<Var>(name, type);
  auto list = s::make_unique<IndexList>(release_all(s::move(indexes)));
  auto node = s::make_unique<Indexing>(var.get(), list.get(), type);
  var.release();
  list.release();
  return Expr{s::move(node), type};
}

// target ( [first] : [last] ); the length is not known statically.
Expr Parser::parse_substring(Expr target) {
  const Token& open = peek();
  if (target.type.type != TY::CHARACTER and target.type.type != TY::UNKNOWN)
    error(open, "substring of a non-CHARACTER value");
  expect(TT::LPAREN, "'('");
  s::unique_ptr<ASTNode> first;
  if (not at(TT::COLON)) first = parse_expr().node;
  expect(TT::COLON, "':'");
  s::unique_ptr<ASTNode> last;
  if (not at(TT::RPAREN)) last = parse_expr().node;
  expect(TT::RPAREN, "')'");
  FunType type(TY::CHARACTER, VT::VARLEN);
  auto node = s::make_unique<Substring>(
      target.node.get(), first.get(), last.get(), type);
  target.node.release();
  first.release();
  last.release();
  return Expr{s::move(node), type};
}

// ( [expr {, expr}] )
s::vector<s::unique_ptr<ASTNode>> Parser::parse_arg_list() {
  s::vector<s::unique_ptr<ASTNode>> args;
  expect(TT::LPAREN, "'('");
  if (accept(TT::RPAREN)) return args;
  do {
    if (at(TT::STAR))
      error(peek(), "unsupported alternate return argument '*'");
    args.push_back(parse_expr().node);
  } while (accept(TT::COMMA));
  expect(TT::RPAREN, "')'");
  return args;
}

} // namespace f77i
