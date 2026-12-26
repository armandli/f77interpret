#include <parser.h>

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <parser_util.h>

namespace f77i {

namespace {

// Result types gfortran lets a FUNCTION and its ENTRY names have: the same
// type, two CHARACTER types, or two of default INTEGER, REAL, DOUBLE
// PRECISION, COMPLEX and LOGICAL (they share storage).
bool compatible_results(FunType a, FunType b) {
  auto is_default = [](FunType t) {
    return t.type == TY::DOUBLE or
           ((t.type == TY::INTEGER or t.type == TY::REAL or
             t.type == TY::COMPLEX or t.type == TY::LOGICAL) and
            t.size == default_size(t.type));
  };
  if (a.type == TY::UNKNOWN or b.type == TY::UNKNOWN) return true;
  if (a.type == TY::CHARACTER or b.type == TY::CHARACTER)
    return a.type == b.type;
  if (a.type == b.type and a.size == b.size) return true;
  return is_default(a) and is_default(b);
}

} // namespace

// ------------------------------------------------------------------
// block structure
// ------------------------------------------------------------------

// The current statement's label closes every innermost DO loop it is the
// terminal of; an open construct between them means improper nesting.
void Parser::end_do_loops(const Token& t) {
  if (not ends_do_loop()) return;
  const Construct& top = mUnit.constructs.back();
  if (top.terminal != mLabel)
    error(t, "statement " + s::to_string(mLabel) + " ends a DO loop but " +
          describe(top) + " is not closed (constructs must nest)");
  while (not mUnit.constructs.empty() and
         mUnit.constructs.back().terminal == mLabel)
    close_construct();
}

void Parser::close_construct() {
  const Construct& top = mUnit.constructs.back();
  close_block(top.block);
  if (top.kind == CK::IF) close_block(top.outer);
  if (not top.var.empty()) mUnit.do_vars.erase(SymbolTable::key(top.var));
  if (top.terminal != kInvalidLabel) {
    auto it = mUnit.do_terminals.find(top.terminal);
    if (--it->second == 0) mUnit.do_terminals.erase(it);
  }
  mUnit.constructs.pop_back();
}

void Parser::check_unclosed(const Token& end) const {
  if (mUnit.constructs.empty()) return;
  const Construct& top = mUnit.constructs.back();
  s::string missing =
      top.terminal != kInvalidLabel
          ? "statement " + s::to_string(top.terminal)
          : top.kind == CK::IF ? s::string("END IF") : s::string("END DO");
  error(end, describe(top) + " is not closed before END (missing " +
        missing + ")");
}

// ( expr )
Expr Parser::parse_condition() {
  expect(TT::LPAREN, "'('");
  Expr cond = parse_expr();
  expect(TT::RPAREN, "')'");
  return cond;
}

// ------------------------------------------------------------------
// IF
// ------------------------------------------------------------------

// IF (e) THEN opens a block IF; IF (e) l1, l2, l3 is an arithmetic IF;
// anything else after the condition is a logical IF's statement.
void Parser::parse_if() {
  const Token& start = peek();
  ++mPos;
  Expr cond = parse_condition();
  if (at(TT::THEN) and mPos + 1 == mEnd) {
    check_terminal(start, "block IF");
    check_logical(cond, start, "IF");
    ++mPos;
    auto node = s::make_unique<If>(cond.node.get(), mLabel);
    cond.node.release();
    If& block = *node;
    append(current_body().stmts, s::move(node));
    int line = start.lno + 1;
    block.line = line;
    int outer = open_block("IF block", line, current_block());
    int branch = open_block("IF block", line, outer);
    mUnit.constructs.push_back(Construct{&block.blocks.back(), &block,
                                         &start, {}, kInvalidLabel, branch,
                                         outer, CK::IF});
    return;
  }
  if (at(TT::INT_LITERAL)) {
    add_statement(parse_arith_if(s::move(cond), start), start);
    return;
  }
  check_logical(cond, start, "IF");
  auto node = s::make_unique<If>(cond.node.get(), mLabel);
  cond.node.release();
  // the label belongs to the IF statement, not to its statement
  int label = mLabel;
  mLabel = kInvalidLabel;
  s::unique_ptr<ASTNode> consequent = parse_consequent();
  consequent->line = start.lno + 1;
  append(node->blocks.back().stmts, s::move(consequent));
  mLabel = label;
  add_statement(s::move(node), start);
}

// l1, l2, l3 after the condition of an arithmetic IF
s::unique_ptr<ASTNode> Parser::parse_arith_if(Expr cond, const Token& start) {
  if (not real_or_integer(cond.type.type))
    error(start, "arithmetic IF expression must be INTEGER, REAL or DOUBLE "
          "PRECISION, not " + type_text(cond.type));
  s::array<int, 3> labels{};
  for (s::size_t i = 0; i < labels.size(); ++i) {
    if (i > 0) expect(TT::COMMA, "','");
    labels[i] = parse_label_ref(LR::BRANCH);
  }
  auto node = s::make_unique<ArithIf>(cond.node.get(), labels, mLabel);
  cond.node.release();
  return node;
}

void Parser::parse_else_if() {
  const Token& start = peek();
  ++mPos;
  Expr cond = parse_condition();
  expect(TT::THEN, "THEN");
  check_terminal(start, "ELSE IF");
  if (mUnit.constructs.empty() or mUnit.constructs.back().kind != CK::IF)
    error(start, mUnit.constructs.empty()
                     ? s::string("ELSE IF without a matching IF THEN")
                     : "ELSE IF inside " +
                           describe(mUnit.constructs.back()));
  Construct& top = mUnit.constructs.back();
  auto& block = static_cast<If&>(*top.node);
  if (block.blocks.size() > block.conditions.size())
    error(start, "ELSE IF after the ELSE of " + describe(top));
  check_logical(cond, start, "ELSE IF");
  block.conditions.push_back(cond.node.get());
  cond.node.release();
  block.blocks.emplace_back();
  block.blocks.back().label = mLabel;
  block.blocks.back().line = start.lno + 1;
  top.body = &block.blocks.back();
  close_block(top.block);
  top.block = open_block("ELSE IF block", start.lno + 1, top.outer);
}

void Parser::parse_else() {
  const Token& start = peek();
  ++mPos;
  check_terminal(start, "ELSE");
  if (mUnit.constructs.empty() or mUnit.constructs.back().kind != CK::IF)
    error(start, mUnit.constructs.empty()
                     ? s::string("ELSE without a matching IF THEN")
                     : "ELSE inside " + describe(mUnit.constructs.back()));
  Construct& top = mUnit.constructs.back();
  auto& block = static_cast<If&>(*top.node);
  if (block.blocks.size() > block.conditions.size())
    error(start, "second ELSE in " + describe(top));
  block.blocks.emplace_back();
  block.blocks.back().label = mLabel;
  block.blocks.back().line = start.lno + 1;
  top.body = &block.blocks.back();
  close_block(top.block);
  top.block = open_block("ELSE block", start.lno + 1, top.outer);
}

// The Continue that carries the label of an END, END IF or END DO.
void Parser::append_continue(CmpStmt& body, const Token& start) {
  auto node = s::make_unique<Continue>(mLabel);
  node->line = start.lno + 1;
  append(body.stmts, s::move(node));
}

// A labelled END IF becomes a Continue after the If: a branch to it
// continues after the block.
void Parser::parse_end_if() {
  const Token& start = peek();
  ++mPos;
  check_terminal(start, "END IF");
  if (mUnit.constructs.empty() or mUnit.constructs.back().kind != CK::IF)
    error(start, mUnit.constructs.empty()
                     ? s::string("END IF without a matching IF THEN")
                     : "END IF inside " + describe(mUnit.constructs.back()));
  close_construct();
  if (mLabel != kInvalidLabel) append_continue(current_body(), start);
}

// ------------------------------------------------------------------
// DO
// ------------------------------------------------------------------

// DO [label [,]] var = e1, e2 [, e3]. The variable is a scalar INTEGER,
// REAL or DOUBLE PRECISION variable (REAL and DOUBLE PRECISION are a
// deleted feature gfortran -std=legacy accepts), not active in an
// enclosing loop; the step must not be a constant zero.
void Parser::parse_do() {
  const Token& start = peek();
  ++mPos;
  check_terminal(start, "DO");
  int terminal = kInvalidLabel;
  if (at(TT::INT_LITERAL)) terminal = parse_label_ref(LR::DO);
  if (terminal != kInvalidLabel and terminal == mLabel)
    error(start, "DO statement cannot be its own terminal statement");
  accept(TT::COMMA);
  const Token& var_tok = peek();
  s::string_view name = expect_name("DO variable name");
  check_unit_name(var_tok, "be a DO variable");
  note_use(name);
  NameInfo info = resolve(name);
  if (info.is_array or at(TT::LPAREN))
    error(var_tok, "DO variable " + quoted(name) +
          " must be a scalar variable");
  if (info.param or info.procedure or info.stmt_func)
    error(var_tok, quoted(name) + " is not a variable");
  check_typed(var_tok, info.type);
  if (not real_or_integer(info.type.type))
    error(var_tok, "DO variable " + quoted(name) + " must be INTEGER, REAL "
          "or DOUBLE PRECISION, not " + type_text(info.type));
  if (mUnit.do_vars.contains(SymbolTable::key(name)))
    error(var_tok, "DO variable " + quoted(name) + " is already the "
          "variable of an enclosing DO loop");
  expect(TT::EQUALS, "'='");
  auto bound = [&](const char* what) {
    Expr e = parse_expr();
    if (not real_or_integer(e.type.type))
      error(start, s::string(what) + " of a DO loop must be INTEGER, REAL "
            "or DOUBLE PRECISION, not " + type_text(e.type));
    return e;
  };
  Expr first = bound("initial value");
  expect(TT::COMMA, "','");
  Expr last = bound("limit");
  Expr step{nullptr, FunType(TY::VOID)};
  if (accept(TT::COMMA)) {
    step = bound("step");
    bool zero = step.type.type == TY::INTEGER
        ? const_int(step.node.get(), start) == 0LL
        : const_real(step.node.get(), start) == 0.0;
    if (zero) error(start, "step of a DO loop cannot be zero");
  }
  Expr var = make_var(name, info.type);
  auto node = s::make_unique<Do>(var.node.get(), first.node.get(),
                                 last.node.get(), step.node.get(), terminal,
                                 mLabel);
  var.node.release();
  first.node.release();
  last.node.release();
  step.node.release();
  CmpStmt& body = node->body;
  open_loop(s::move(node), body, start, name, terminal);
}

// DO [label [,]] WHILE (e)
void Parser::parse_do_while() {
  const Token& start = peek();
  ++mPos;
  check_terminal(start, "DO");
  int terminal = kInvalidLabel;
  if (at(TT::INT_LITERAL)) terminal = parse_label_ref(LR::DO);
  accept(TT::COMMA);
  if (not accept(TT::WHILE)) {
    if (has_top_level(TT::EQUALS, mPos))
      error(start, "DO statement needs a ',' after the initial value");
    unexpected(peek());
  }
  if (terminal != kInvalidLabel and terminal == mLabel)
    error(start, "DO statement cannot be its own terminal statement");
  Expr cond = parse_condition();
  check_logical(cond, start, "DO WHILE");
  auto node = s::make_unique<DoWhile>(cond.node.get(), terminal, mLabel);
  cond.node.release();
  CmpStmt& body = node->body;
  open_loop(s::move(node), body, start, {}, terminal);
}

void Parser::open_loop(
    s::unique_ptr<ASTNode> loop,
    CmpStmt& body,
    const Token& at,
    s::string_view var,
    int terminal)
{
  ASTNode* node = loop.get();
  node->line = at.lno + 1;
  append(current_body().stmts, s::move(loop));
  CK kind = var.empty() ? CK::DO_WHILE : CK::DO;
  int block = open_block(var.empty() ? "DO WHILE loop" : "DO loop",
                         at.lno + 1, current_block());
  mUnit.constructs.push_back(
      Construct{&body, node, &at, var, terminal, block, block, kind});
  if (not var.empty()) mUnit.do_vars.insert(SymbolTable::key(var));
  if (terminal != kInvalidLabel) ++mUnit.do_terminals[terminal];
}

// END DO closes the innermost DO or DO WHILE. For a loop with a terminal
// label it must carry that label (and closes every loop sharing it); a
// labelled END DO becomes a Continue ending the loop body.
void Parser::parse_end_do() {
  const Token& start = peek();
  ++mPos;
  if (mUnit.constructs.empty())
    error(start, "END DO without a matching DO");
  const Construct& top = mUnit.constructs.back();
  if (top.kind == CK::IF)
    error(start, "END DO inside " + describe(top));
  if (top.terminal != kInvalidLabel and mLabel != top.terminal)
    error(start, "END DO of " + describe(top) + " must be labelled " +
          s::to_string(top.terminal));
  if (mLabel != kInvalidLabel) append_continue(*top.body, start);
  if (top.terminal != kInvalidLabel) {
    end_do_loops(start);
    return;
  }
  close_construct();
  if (ends_do_loop())
    error(start, "END DO " + s::to_string(mLabel) + " closes an inner DO "
          "loop but is the terminal of an enclosing one");
}

// ------------------------------------------------------------------
// branches
// ------------------------------------------------------------------

// GO TO label, computed GO TO (labels) [,] index, assigned GO TO var
// [[,] (labels)]. gfortran requires an INTEGER index and an INTEGER
// variable that some ASSIGN of the unit sets (checked at END).
s::unique_ptr<ASTNode> Parser::parse_goto() {
  const Token& start = peek();
  ++mPos;
  check_terminal(start, "GO TO");
  if (at(TT::INT_LITERAL))
    return s::make_unique<Goto>(
        nullptr, s::vector<int>{parse_label_ref(LR::BRANCH)}, mLabel);
  if (at(TT::LPAREN)) {
    s::vector<int> labels = parse_label_list(LR::BRANCH);
    accept(TT::COMMA);
    Expr index = parse_expr();
    if (index.type.type != TY::INTEGER and index.type.type != TY::UNKNOWN)
      error(start, "computed GO TO index must be INTEGER, not " +
            type_text(index.type));
    auto node = s::make_unique<ComputedGoto>(
        s::move(labels), index.node.get(), mLabel);
    index.node.release();
    return node;
  }
  if (mPos == mEnd or not is_name(peek().type))
    error(peek(), "expected a statement label, '(' or a variable after "
          "GO TO");
  const Token& var_tok = peek();
  s::string_view name = expect_name("variable name");
  NameInfo info = resolve(name);
  check_typed(var_tok, info.type);
  TY type = info.type.type;
  if (info.is_array or info.param or info.procedure or info.stmt_func or
      (type != TY::INTEGER and type != TY::UNKNOWN))
    error(var_tok, "assigned GO TO needs a scalar INTEGER variable, not " +
          quoted(name));
  s::vector<int> labels;
  if (accept(TT::COMMA) or at(TT::LPAREN) or at(TT::CMPX_LITERAL))
    labels = parse_label_list(LR::BRANCH);
  mUnit.deferred.push_back(Deferred{&var_tok, name, DK::ASSIGNED_GOTO});
  Expr var = make_var(name, info.type);
  auto node = s::make_unique<Goto>(var.node.get(), s::move(labels), mLabel);
  var.node.release();
  return node;
}

// ASSIGN label TO var, var a scalar default INTEGER variable (gfortran).
s::unique_ptr<ASTNode> Parser::parse_assign() {
  ++mPos;
  int target = parse_label_ref(LR::ASSIGN);
  expect(TT::TO, "TO");
  const Token& var_tok = peek();
  s::string_view name = expect_name("variable name");
  check_unit_name(var_tok, "be assigned a label");
  note_use(name);
  NameInfo info = resolve(name);
  check_typed(var_tok, info.type);
  FunType type = info.type;
  if (info.is_array or at(TT::LPAREN) or info.param or info.procedure or
      info.stmt_func or
      (type.type != TY::UNKNOWN and
       (type.type != TY::INTEGER or type.size != default_size(TY::INTEGER))))
    error(var_tok, "ASSIGN needs a scalar default INTEGER variable, not " +
          quoted(name));
  mUnit.assigned.insert(SymbolTable::key(name));
  Expr var = make_var(name, type);
  auto node = s::make_unique<AssignLabel>(var.node.get(), target, mLabel);
  var.node.release();
  return node;
}

// ------------------------------------------------------------------
// procedures
// ------------------------------------------------------------------

// ENTRY name [( [dummy {, dummy}] )], only in a FUNCTION or SUBROUTINE and
// outside DO loops and IF blocks; * dummies only in a SUBROUTINE. A
// SUBROUTINE entry name is a procedure; a FUNCTION entry name is a result
// variable typed like any name. Conflicts with later declarations and the
// result types are checked at END (finish_entries).
s::unique_ptr<ASTNode> Parser::parse_entry() {
  const Token& start = peek();
  ++mPos;
  if (not subprogram())
    error(start, mUnit.kind == UK::MAIN
                     ? "ENTRY statement in a main program"
                     : "ENTRY statement in a BLOCK DATA unit");
  if (not mUnit.constructs.empty())
    error(start, "ENTRY statement inside " +
          describe(mUnit.constructs.back()));
  const Token& name_tok = peek();
  s::string_view name = expect_name("entry name");
  if (same_name(name, mUnit.name))
    error(name_tok, "ENTRY name " + quoted(name) + " is the name of the "
          "unit");
  if (not mUnit.entry_names.insert(SymbolTable::key(name)).second)
    error(name_tok, "duplicate ENTRY " + quoted(name));
  Symbol& sym = mSymbols->declare(name);
  if (sym.external or sym.intrinsic)
    error(name_tok, "ENTRY name " + quoted(name) + " is declared " +
          (sym.external ? "EXTERNAL" : "INTRINSIC"));
  // gfortran: "VARIABLE attribute conflicts with PROCEDURE attribute",
  // "cannot be called recursively"
  if (sym.used or sym.value_arg)
    error(name_tok, "ENTRY name " + quoted(name) + " is already used as a "
          "variable");
  // a FUNCTION entry may have the name of an intrinsic referenced before
  if (sym.called or (sym.func_ref and mUnit.kind == UK::SUBROUTINE))
    error(name_tok, "ENTRY name " + quoted(name) + " is already called in "
          "its own unit (RECURSIVE is not supported)");
  sym.func_ref = false;
  if (mUnit.kind == UK::SUBROUTINE) sym.external = true;
  s::vector<s::string_view> params;
  if (at(TT::LPAREN)) params = parse_dummy_args(mUnit.kind == UK::SUBROUTINE);
  for (s::string_view p : params) {
    if (p == "*") continue;
    Symbol& dummy = mSymbols->declare(p);
    if (mUnit.entry_names.contains(SymbolTable::key(p)) or dummy.is_param() or
        dummy.in_common or dummy.intrinsic or
        dummy.stmt_func or dummy.saved or dummy.initialized or
        dummy.equivalenced)
      error(name_tok, quoted(p) + " cannot be a dummy argument of ENTRY " +
            quoted(name));
    if (dummy.exec_used and not dummy.dummy)
      mUnit.deferred.push_back(Deferred{&name_tok, p, DK::ENTRY_DUMMY});
    dummy.dummy = true;
    note_untyped(name_tok, p);
  }
  if (mUnit.kind == UK::FUNCTION) note_untyped(name_tok, name);
  add_global_name(name, name_tok,
                  mUnit.kind == UK::SUBROUTINE ? "SUBROUTINE" : "FUNCTION");
  auto node = s::make_unique<Entry>(name, s::move(params), mLabel);
  mUnit.entries.push_back(PendingEntry{&name_tok, node.get()});
  return node;
}

// At END: an entry name is not also a dummy, PARAMETER, array, COMMON or
// DATA variable, statement function or saved; FUNCTION entries get their
// result types, which must be compatible with the function's. References
// to a dummy procedure before the ENTRY that introduces it, or to a
// statement function before its definition, name no global procedure.
void Parser::finish_entries() {
  if (not mUnit.entries.empty() or not mUnit.stmt_funcs.empty())
    mGlobalRefs.erase(
        s::remove_if(
            mGlobalRefs.begin() +
                static_cast<s::ptrdiff_t>(mUnit.first_ref),
            mGlobalRefs.end(),
            [&](const GlobalRef& ref) {
              auto sym = mSymbols->find(ref.at->value);
              return sym and (sym->get().dummy or sym->get().stmt_func);
            }),
        mGlobalRefs.end());
  FunType result = mUnit.kind == UK::FUNCTION
      ? mSymbols->type_of(mUnit.function) : FunType(TY::VOID);
  for (const PendingEntry& e : mUnit.entries) {
    s::string_view name = e.node->name;
    const Symbol& sym = mSymbols->find(name)->get();
    const char* conflict = sym.dummy ? "a dummy argument"
                         : sym.is_param() ? "a PARAMETER"
                         : sym.is_array() ? "an array"
                         : sym.in_common ? "in COMMON"
                         : sym.stmt_func ? "a statement function"
                         : sym.saved ? "saved"
                         : sym.initialized ? "initialized by DATA"
                         : sym.equivalenced ? "in EQUIVALENCE"
                         : mUnit.kind == UK::FUNCTION and
                           (sym.external or sym.intrinsic)
                             ? "a procedure" : nullptr;
    if (conflict != nullptr)
      error(*e.at, "ENTRY name " + quoted(name) + " cannot be " + conflict);
    if (mUnit.kind != UK::FUNCTION) continue;
    e.node->rtype = mSymbols->type_of(name);
    if (not compatible_results(result, e.node->rtype))
      error(*e.at, "ENTRY " + quoted(name) + " of type " +
            type_text(e.node->rtype) + " cannot share the result of "
            "FUNCTION " + quoted(mUnit.function) + " of type " +
            type_text(result) + " (gfortran allows only equal types, "
            "CHARACTER with CHARACTER, or default INTEGER, REAL, DOUBLE "
            "PRECISION, COMPLEX and LOGICAL)");
  }
}

s::unique_ptr<ASTNode> Parser::parse_call() {
  ++mPos;
  const Token& name_tok = peek();
  s::string_view name = expect_name("subroutine name");
  check_call(name_tok);
  check_recursion(name_tok);
  note_call(name_tok);
  Symbol& sym = mSymbols->declare(name);
  sym.sub_ref = true;
  bool intrinsic = not sym.external and not sym.dummy and
                   is_gnu_intrinsic_subroutine(name);
  if (intrinsic) check_passed(name_tok, s::nullopt);
  add_global_ref(name_tok, FunType(TY::VOID), true, intrinsic);
  s::vector<Expr> args;
  ArgRules rules{.alt_returns = true};
  if (auto info = find_intrinsic_subroutine(name); intrinsic and info) {
    rules.dummies = info->get().arguments();
    rules.intrinsic = true;
  }
  if (at(TT::LPAREN)) args = parse_arg_list(name_tok, rules);
  return s::make_unique<Call>(
      name, release_all(s::move(args)), FunType(TY::VOID), mLabel);
}

// RETURN [e]; e, an INTEGER alternate return index, only in a SUBROUTINE.
// gfortran accepts a plain RETURN in a main program.
s::unique_ptr<ASTNode> Parser::parse_return() {
  const Token& start = peek();
  ++mPos;
  check_terminal(start, "RETURN");
  Expr value{nullptr, FunType(TY::VOID)};
  if (mPos < mEnd) {
    if (mUnit.kind != UK::SUBROUTINE)
      error(start, "alternate RETURN is allowed only in a SUBROUTINE");
    value = parse_expr();
    if (value.type.type != TY::INTEGER and value.type.type != TY::UNKNOWN)
      error(start, "alternate RETURN index must be INTEGER, not " +
            type_text(value.type));
  }
  auto node = s::make_unique<Return>(value.node.get(), mLabel);
  value.node.release();
  return node;
}

// STOP [code] or PAUSE [code]: gfortran -std=legacy takes any INTEGER or
// CHARACTER expression as the code (F77 allows 1 to 5 digits or a
// character constant).
s::unique_ptr<ASTNode> Parser::parse_stop() {
  const Token& start = peek();
  bool pause = start.type == TT::PAUSE;
  const char* stmt = pause ? "PAUSE" : "STOP";
  ++mPos;
  check_terminal(start, stmt);
  Expr code{nullptr, FunType(TY::VOID)};
  if (mPos < mEnd) {
    bool hollerith = at(TT::HOLLERITH);
    // gfortran reads STOP 2HABCD and STOP 1HA, 2 as a Hollerith code with
    // more after it: "Syntax error in STOP statement"
    if (hollerith and mPos + 1 < mEnd)
      error(start, "syntax error in " + s::string(stmt) + " statement");
    code = parse_expr();
    // STOP (2HAB): parentheses leave no node
    hollerith = hollerith or is_hollerith(code.node.get());
    TY type = code.type.type;
    if (hollerith or (type != TY::INTEGER and type != TY::CHARACTER and
                      type != TY::UNKNOWN))
      error(start, s::string(stmt) + " code must be INTEGER or CHARACTER");
  }
  s::unique_ptr<ASTNode> node;
  if (pause)
    node = s::make_unique<Pause>(code.node.get(), mLabel);
  else
    node = s::make_unique<Stop>(code.node.get(), mLabel);
  code.node.release();
  return node;
}

} // namespace f77i
