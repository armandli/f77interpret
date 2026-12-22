#include <parser.h>

#include <cassert>
#include <cctype>
#include <cstdint>

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <utility>

#include <exception.h>
#include <parser_util.h>
#include <typing.h>

namespace f77i {

namespace {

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

bool starts_with_do_label(s::string_view name) {
  return name.size() > 2 and
         s::toupper(static_cast<unsigned char>(name[0])) == 'D' and
         s::toupper(static_cast<unsigned char>(name[1])) == 'O' and
         s::isdigit(static_cast<unsigned char>(name[2]));
}

Expr make_binary(BOP op, Expr left, Expr right, FunType type) {
  auto node = s::make_unique<BinaryOp>(
      op, left.node.get(), right.node.get(), type);
  left.node.release();
  right.node.release();
  return Expr{s::move(node), type};
}

} // namespace

Parser::Parser(const s::vector<Token>& tokens)
  : mTokens(tokens),
    mSymbols(nullptr),
    mUnit(),
    mStmtArgs(),
    mMatch(),
    mParamChars(),
    mStmtName(),
    mMatchBase(0),
    mPos(0),
    mEnd(0),
    mDataBudget(0),
    mEof(TT::END_OF_FILE,
         tokens.empty() ? 0 : tokens.back().lno,
         tokens.empty() ? 0 : tokens.back().llno,
         s::string_view{}),
    mLabel(kInvalidLabel),
    mDirectArg(false) {}

s::unique_ptr<TransUnit> Parser::parse() {
  mPos = 0;
  mStmtArgs.clear();
  mParamChars.clear();
  mStmtName = {};
  mDirectArg = false;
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

// Value of a statement label: 1 to 5 digits, not all zero, blanks
// ignored (F77 3.4); -1 when text is not one.
int Parser::label_value(s::string_view text) {
  int value = 0;
  int digits = 0;
  for (char c : text) {
    if (c == ' ' or c == '\t') continue;
    if (not s::isdigit(static_cast<unsigned char>(c)) or ++digits > 5)
      return -1;
    value = value * 10 + (c - '0');
  }
  return digits == 0 or value == 0 ? -1 : value;
}

// ( label {, label} ). The lexer reads a two-label list after a comma
// (GO TO I, (10, 20)) as one complex constant token.
s::vector<int> Parser::parse_label_list() {
  s::vector<int> labels;
  if (at(TT::CMPX_LITERAL)) {
    const Token& t = peek();
    s::string_view text = t.value.substr(1, t.value.size() - 2);
    s::size_t comma = text.find(',');
    for (s::string_view part : {text.substr(0, comma),
                                text.substr(comma + 1)}) {
      int value = label_value(part);
      if (value < 0)
        error(t, "expected a statement label, found " + quoted(part));
      labels.push_back(value);
    }
    ++mPos;
    return labels;
  }
  expect(TT::LPAREN, "'('");
  do {
    labels.push_back(parse_label_ref());
  } while (accept(TT::COMMA));
  expect(TT::RPAREN, "')'");
  return labels;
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

void Parser::begin_unit(
    SymbolTable& table,
    const s::vector<s::string_view>& dummies,
    s::string_view function,
    UK kind)
{
  mSymbols = &table;
  mUnit = UnitState{};
  mUnit.function = function;
  mUnit.kind = kind;
  for (s::string_view name : dummies)
    if (name != "*") table.declare(name).dummy = true;
}

void Parser::finish_unit() {
  for (const Deferred& d : mUnit.deferred) {
    auto sym = mSymbols->find(d.name);
    bool dummy = sym and sym->get().dummy;
    bool param = sym and sym->get().is_param();
    switch (d.kind) {
    case DK::BOUND_VAR: {
      if (not dummy and not param and not (sym and sym->get().in_common))
        error(*d.at, "'" + s::string(d.name) + "' in an array bound must be "
              "a constant, dummy argument or COMMON variable");
      if (mSymbols->type_of(d.name, sym).type != TY::INTEGER)
        error(*d.at, "'" + s::string(d.name) + "' in an array bound must "
              "be INTEGER");
    }

    break; case DK::ASSUMED_LENGTH:
      if (not dummy and not param and
          SymbolTable::key(d.name) != SymbolTable::key(mUnit.function) and
          not (mUnit.kind == UK::FUNCTION and
               mUnit.entry_names.contains(SymbolTable::key(d.name))))
        error(*d.at, "'" + s::string(d.name) + "' of length (*) must be a "
              "dummy argument, PARAMETER or a function result");

    break; case DK::SAVED_BLOCK:
      if (not mUnit.common_blocks.contains(SymbolTable::key(d.name)))
        error(*d.at, "SAVE of COMMON block /" + s::string(d.name) +
              "/ which the unit does not declare");

    break; case DK::ASSIGNED_GOTO:
      if (not mUnit.assigned.contains(SymbolTable::key(d.name)))
        error(*d.at, "variable " + quoted(d.name) + " of an assigned GO TO "
              "is never given a label by ASSIGN");

    break; case DK::ASSIGNED_FORMAT:
      if (not mUnit.assigned.contains(SymbolTable::key(d.name)))
        error(*d.at, "variable " + quoted(d.name) + " used as a format is "
              "never given a FORMAT label by ASSIGN");

    break; default:
      assert(false); // should never get here
    }
  }
  finish_entries();
  mSymbols = nullptr;
}

s::unique_ptr<ASTNode> Parser::parse_unit() {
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
  begin_unit(table, {}, {}, UK::MAIN);
  mUnit.name = name;
  CmpStmt body;
  parse_body(body, true);
  finish_unit();
  auto node = s::make_unique<Prog>(name, s::move(body), label);
  node->symbols = s::move(table);
  return node;
}

s::unique_ptr<ASTNode> Parser::parse_implicit_main() {
  SymbolTable table;
  begin_unit(table, {}, {}, UK::MAIN);
  CmpStmt body;
  parse_body(body, false);
  finish_unit();
  auto node = s::make_unique<Prog>(s::string_view{}, s::move(body));
  node->symbols = s::move(table);
  return node;
}

s::unique_ptr<ASTNode> Parser::parse_subroutine() {
  int label = mLabel;
  ++mPos;
  s::string_view name = expect_name("subroutine name");
  s::vector<s::string_view> params;
  if (at(TT::LPAREN)) params = parse_dummy_args(true);
  end_statement();
  SymbolTable table;
  begin_unit(table, params, {}, UK::SUBROUTINE);
  mUnit.name = name;
  CmpStmt body;
  parse_body(body, true);
  finish_unit();
  auto node = s::make_unique<Sub>(name, s::move(params), s::move(body), label);
  node->symbols = s::move(table);
  return node;
}

// The table exists before the header is parsed: a CHARACTER*(len) prefix may
// not use names, but parsing its length expression resolves them.
s::unique_ptr<ASTNode> Parser::parse_function() {
  int label = mLabel;
  SymbolTable table;
  begin_unit(table, {}, {}, UK::FUNCTION);
  s::optional<FunType> prefix;
  if (type_keyword_end(mPos) != mPos) prefix = parse_type_spec();
  expect(TT::FUNCTION, "FUNCTION");
  s::string_view name = expect_name("function name");
  if (not at(TT::LPAREN))
    error(peek(), "FUNCTION '" + s::string(name) +
          "' requires an argument list");
  s::vector<s::string_view> params = parse_dummy_args(false);
  end_statement();
  begin_unit(table, params, name, UK::FUNCTION);
  mUnit.name = name;
  if (prefix) {
    Symbol& sym = table.declare(name);
    sym.type = *prefix;
    sym.typed = true;
  }
  CmpStmt body;
  parse_body(body, true);
  // the result type may also come from a type statement in the body
  FunType rtype = table.type_of(name);
  finish_unit();
  auto node = s::make_unique<Function>(
      name, s::move(params), rtype, s::move(body), label);
  node->symbols = s::move(table);
  return node;
}

s::unique_ptr<ASTNode> Parser::parse_block_data() {
  int label = mLabel;
  ++mPos;
  s::string_view name;
  if (mPos < mEnd) name = expect_name("block data name");
  end_statement();
  SymbolTable table;
  begin_unit(table, {}, {}, UK::BLOCK_DATA);
  mUnit.name = name;
  CmpStmt body;
  parse_body(body, true);
  finish_unit();
  auto node = s::make_unique<BlockData>(name, s::move(body), label);
  node->symbols = s::move(table);
  return node;
}

// Statements up to and including END. header: the current statement was a
// unit header, already consumed.
void Parser::parse_body(CmpStmt& body, bool header) {
  mUnit.body = &body;
  if (header and not next_statement()) error(peek(), "missing END statement");
  while (true) {
    if (at(TT::END) and mPos + 1 == mEnd) {
      check_terminal(peek(), "END");
      check_unclosed(peek());
      // a labelled END may be a branch target
      if (mLabel != kInvalidLabel)
        append(body.stmts, s::make_unique<Continue>(mLabel));
      ++mPos;
      end_statement();
      return;
    }
    parse_statement();
    end_statement();
    if (not next_statement()) error(peek(), "missing END statement");
  }
}

// ( [dummy {, dummy}] ) with dummy a name, or * (an alternate return
// dummy, kept as "*") when alt_returns; the names must be distinct.
s::vector<s::string_view> Parser::parse_dummy_args(bool alt_returns) {
  s::vector<s::string_view> params;
  expect(TT::LPAREN, "'('");
  if (accept(TT::RPAREN)) return params;
  do {
    if (at(TT::STAR)) {
      if (not alt_returns)
        error(peek(), "alternate return dummy argument '*' is allowed only "
              "in a SUBROUTINE or its ENTRY");
      params.push_back(tok(mPos++).value);
      continue;
    }
    const Token& t = peek();
    s::string_view name = expect_name("dummy argument name");
    for (s::string_view seen : params)
      if (same_name(seen, name))
        error(t, "duplicate dummy argument '" + s::string(name) + "'");
    params.push_back(name);
  } while (accept(TT::COMMA));
  expect(TT::RPAREN, "')'");
  return params;
}

// type [*len] FUNCTION name
bool Parser::is_function_header() const {
  s::size_t i = type_keyword_end(mPos);
  if (i == mPos) return false;
  if (tok(i).type == TT::STAR) {
    ++i;
    if (tok(i).type == TT::LPAREN) i = matching_paren(i);
    ++i;
  }
  return i + 1 < mEnd and tok(i).type == TT::FUNCTION and
         is_name(tok(i + 1).type);
}

// Index after the type keyword starting at token i, or i when there is
// none; DOUBLE COMPLEX is two tokens.
s::size_t Parser::type_keyword_end(s::size_t i) const {
  if (i >= mEnd) return i;
  switch (tok(i).type) {
  case TT::INTEGER: case TT::REAL: case TT::DBLPREC: case TT::COMPLEX:
  case TT::LOGICAL: case TT::CHARACTER:
    return i + 1;

  case TT::DOUBLE:
    return i + 1 < mEnd and tok(i + 1).type == TT::COMPLEX ? i + 2 : i;

  default:
    return i;
  }
}

// ------------------------------------------------------------------
// statements
// ------------------------------------------------------------------

// Block statements (IF THEN, ELSE IF, ELSE, END IF, DO, END DO) open and
// close constructs; every other statement goes to the innermost open
// construct's current body, and its label may end DO loops.
void Parser::parse_statement() {
  const Token& start = peek();
  TT first = start.type;
  bool executable = true;
  switch (classify()) {
  case StmtKind::ASSIGNMENT: {
    s::unique_ptr<ASTNode> node = parse_assignment();
    executable = dynamic_cast<StmtFunc*>(node.get()) == nullptr;
    add_statement(s::move(node), start);
  }

  break; case StmtKind::DO_LOOP:
    parse_do();

  break; case StmtKind::KEYWORD:
    switch (first) {
    case TT::IF:
      parse_if();

    break; case TT::ELSEIF:
      parse_else_if();

    break; case TT::ELSE:
      parse_else();

    break; case TT::ENDIF:
      parse_end_if();

    break; case TT::DO:
      parse_do_while();

    break; case TT::ENDDO:
      parse_end_do();

    break; default:
      executable = is_executable_keyword(first);
      if (not parse_specification(current_body())) {
        add_statement(parse_keyword_statement(), start);
      } else if (first == TT::DATA) {
        // gfortran accepts DATA as the terminal statement of a DO loop
        end_do_loops(start);
      } else {
        check_terminal(start, "specification");
      }
    }

  break; default:
    assert(false); // should never get here
  }
  // F77 3.5: IMPLICIT may follow only PARAMETER, FORMAT and ENTRY
  if (first != TT::IMPLICIT and first != TT::PARAMETER and
      first != TT::FORMAT and first != TT::ENTRY)
    mUnit.implicit_open = false;
  if (executable) mUnit.executable = true;
}

// Dispatch on the leading keyword of a statement that yields one node.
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

  case TT::STOP: case TT::PAUSE:
    return parse_stop();

  case TT::GOTO:
    return parse_goto();

  case TT::ASSIGN:
    return parse_assign();

  case TT::ENTRY:
    return parse_entry();

  case TT::READ: case TT::WRITE: case TT::PRINT: case TT::OPEN:
  case TT::CLOSE: case TT::INQUIRE: case TT::REWIND: case TT::BACKSPACE:
  case TT::ENDFILE:
    return parse_io_statement();

  case TT::FORMAT:
    return parse_format_stmt();

  case TT::TYPE:
    error(first, "TYPE statement (a DEC extension of PRINT) is not "
          "supported; use PRINT");

  case TT::IDENTIFIER:
    error(first, "unrecognized statement starting with '" +
          s::string(first.value) + "'");

  default:
    if (not is_name(first.type)) unexpected(first);
    unsupported(first);
  }
}

// The statement of a logical IF: any executable statement except DO, a
// block IF statement, END DO, END or another logical IF (an arithmetic IF
// is allowed, as in gfortran).
s::unique_ptr<ASTNode> Parser::parse_consequent() {
  const Token& first = peek();
  if (mPos == mEnd)
    error(first, "logical IF without a statement after its condition");
  switch (classify()) {
  case StmtKind::ASSIGNMENT: {
    s::unique_ptr<ASTNode> node = parse_assignment();
    if (dynamic_cast<StmtFunc*>(node.get()) != nullptr)
      error(first, "statement function definition in a logical IF");
    return node;
  }

  case StmtKind::DO_LOOP:
    error(first, "DO statement not allowed in a logical IF");

  case StmtKind::KEYWORD:
    switch (first.type) {
    case TT::IF: {
      // an arithmetic IF is allowed, another logical IF is not
      ++mPos;
      Expr cond = parse_condition();
      if (not at(TT::INT_LITERAL))
        error(first, "logical IF statement not allowed in a logical IF");
      return parse_arith_if(s::move(cond), first);
    }

    case TT::ELSEIF: case TT::ELSE: case TT::ENDIF: case TT::DO:
    case TT::ENDDO:
      error(first, quoted(first.value) +
            " statement not allowed in a logical IF");

    case TT::IDENTIFIER:
      return parse_keyword_statement();

    default:
      if (not is_executable_keyword(first.type))
        error(first, quoted(first.value) +
              " statement not allowed in a logical IF");
      return parse_keyword_statement();
    }

  default:
    assert(false); // should never get here
  }
  return nullptr;
}

// A statement function dummy shadows the unit's name inside the body: a
// scalar of the name's type, never an intrinsic or array.
Parser::NameInfo Parser::resolve(s::string_view name) const {
  if (is_stmt_arg(name))
    return NameInfo{mSymbols->type_of(name), false, false, false, false,
                    false};
  auto sym = mSymbols->find(name);
  if (not sym)
    return NameInfo{mSymbols->implicit_type(name), false, false, false,
                    false, true};
  const Symbol& entry = sym->get();
  // gfortran ignores a type statement for an intrinsic name (INTEGER ABS)
  bool may_be_intrinsic = not entry.external and not entry.dummy and
                          not entry.stmt_func and not entry.in_common and
                          not entry.is_param() and not entry.is_array();
  return NameInfo{mSymbols->type_of(name, sym), entry.is_array(),
                  entry.stmt_func, entry.is_param(),
                  entry.external or entry.intrinsic, may_be_intrinsic};
}

// The intrinsic a reference NAME(...) calls; looked up only for references
// with an argument list.
s::optional<s::reference_wrapper<const IntrinsicInfo>> Parser::intrinsic_of(
    s::string_view name,
    const NameInfo& info) const
{
  if (not info.may_be_intrinsic) return s::nullopt;
  return find_intrinsic(name);
}

bool Parser::is_stmt_arg(s::string_view name) const {
  for (s::string_view arg : mStmtArgs)
    if (same_name(arg, name)) return true;
  return false;
}

// Assignment or, for NAME(...) = with NAME not an array before the first
// executable statement, a statement function definition.
s::unique_ptr<ASTNode> Parser::parse_assignment() {
  const Token& start = peek();
  s::string_view name = start.value;
  ++mPos;
  NameInfo info = resolve(name);
  if (info.param)
    error(start, "PARAMETER '" + s::string(name) + "' cannot be assigned");
  if (info.procedure)
    error(start, "'" + s::string(name) + "' is a procedure, not a variable");
  Expr target = make_var(name, info.type);
  if (at(TT::LPAREN)) {
    if (info.is_array) {
      target = parse_array_element(name, info.type);
      if (at(TT::LPAREN)) target = parse_substring(s::move(target));
    } else if (group_has_colon(mPos)) {
      target = parse_substring(s::move(target));
    } else if (not mUnit.executable) {
      return parse_stmt_func(name, info.type);
    } else {
      error(start, "'" + s::string(name) + "' is not an array (statement "
            "function definition after an executable statement)");
    }
  } else if (not mUnit.do_vars.empty() and
             mUnit.do_vars.contains(SymbolTable::key(name))) {
    error(start, "DO variable " + quoted(name) +
          " cannot be assigned inside its loop");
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

// name ( [dummy {, dummy}] ) = expr, at the '('. The dummies are scalars
// local to the body; it may reference earlier statement functions but not
// itself.
s::unique_ptr<ASTNode> Parser::parse_stmt_func(
    s::string_view name,
    FunType type)
{
  const Token& open = peek();
  s::vector<s::string_view> params = parse_dummy_args(false);
  for (s::string_view p : params) {
    auto sym = mSymbols->find(p);
    if (sym and (sym->get().is_array() or sym->get().stmt_func))
      error(open, "statement function dummy argument '" + s::string(p) +
            "' must not be an array or statement function name");
  }
  expect(TT::EQUALS, "'='");
  mStmtArgs = s::move(params);
  mStmtName = name;
  Expr value = parse_expr();
  params = s::move(mStmtArgs);
  mStmtArgs.clear();
  mStmtName = {};
  auto node = s::make_unique<StmtFunc>(
      name, s::move(params), value.node.get(), type, mLabel);
  value.node.release();
  // later references must not take an intrinsic's type (CHAR(X) = X + 1.0)
  mSymbols->declare(name).stmt_func = true;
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

// .NOT. does not repeat (F77 l-factor; gfortran rejects .NOT. .NOT. A); it
// keeps its operand's kind.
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
    if (leading_number(t.value) > INT32_MAX)
      error(t, "integer constant " + s::string(t.value) +
            " is too big for INTEGER*4");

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
  const Token& name_tok = peek();
  s::string_view name = name_tok.value;
  ++mPos;
  bool direct_arg = mDirectArg;
  mDirectArg = false;
  NameInfo info = resolve(name);
  FunType type = info.type;
  if (not at(TT::LPAREN)) {
    // gfortran: "Statement function 'sf' is not allowed as an actual
    // argument", "Function 'f' requires an argument list"
    if (info.stmt_func and direct_arg)
      error(name_tok, "statement function '" + s::string(name) +
            "' is not allowed as an actual argument");
    if ((info.procedure or info.stmt_func) and not direct_arg)
      error(name_tok, "procedure '" + s::string(name) +
            "' requires an argument list");
    return make_var(name, type);
  }
  if (info.is_array) {
    Expr element = parse_array_element(name, type);
    if (at(TT::LPAREN) and group_has_colon(mPos))
      return parse_substring(s::move(element));
    return element;
  }
  if (group_has_colon(mPos)) return parse_substring(make_var(name, type));
  if (not mStmtName.empty() and
      same_name(name, mStmtName) and
      not is_stmt_arg(name))
    error(name_tok, "statement function '" + s::string(name) +
          "' references itself");
  s::vector<Expr> args = parse_arg_list(false);
  type = call_type(name_tok, info, intrinsic_of(name, info), args);
  return Expr{
    s::make_unique<Call>(name, release_all(s::move(args)), type),
    type,
  };
}

// An intrinsic's result type follows from its arguments (ABS(I2) is
// INTEGER*2); any other function has the type of its name.
FunType Parser::call_type(
    const Token& name,
    const NameInfo& info,
    s::optional<s::reference_wrapper<const IntrinsicInfo>> intrinsic,
    const s::vector<Expr>& args) const
{
  if (not intrinsic) return info.type;
  s::vector<FunType> types;
  types.reserve(args.size());
  for (const Expr& arg : args)
    types.push_back(arg.type);
  if (not same_type_args(*intrinsic, types))
    error(name, "arguments of " + s::string(name.value) +
          " must have the same type");
  return intrinsic_result(*intrinsic, types);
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

// ( [arg {, arg}] ) with arg an expression, or *label (an alternate return
// argument) when alt_returns.
s::vector<Expr> Parser::parse_arg_list(bool alt_returns) {
  s::vector<Expr> args;
  expect(TT::LPAREN, "'('");
  if (accept(TT::RPAREN)) return args;
  do {
    if (at(TT::STAR)) {
      if (not alt_returns)
        error(peek(), "alternate return argument '*' is allowed only in a "
              "CALL statement");
      ++mPos;
      auto node = s::make_unique<AltReturn>(parse_label_ref());
      args.push_back(Expr{s::move(node), FunType(TY::VOID)});
      continue;
    }
    TT next = tok(mPos + 1).type;
    mDirectArg = mPos < mEnd and is_name(peek().type) and
                 (next == TT::COMMA or next == TT::RPAREN);
    args.push_back(parse_expr());
  } while (accept(TT::COMMA));
  expect(TT::RPAREN, "')'");
  return args;
}

} // namespace f77i
