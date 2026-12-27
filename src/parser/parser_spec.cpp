#include <parser.h>

#include <cassert>
#include <cctype>
#include <cmath>
#include <cstdint>

#include <algorithm>
#include <bit>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <parser_util.h>
#include <typing.h>

namespace f77i {

namespace {

TY keyword_type(TT type) {
  switch (type) {
  case TT::INTEGER:   return TY::INTEGER;
  case TT::REAL:      return TY::REAL;
  case TT::DBLPREC:   return TY::DOUBLE;
  case TT::COMPLEX:   return TY::COMPLEX;
  case TT::DOUBLE:    return TY::COMPLEX;  // DOUBLE COMPLEX
  case TT::LOGICAL:   return TY::LOGICAL;
  case TT::CHARACTER: return TY::CHARACTER;
  default:            return TY::UNKNOWN;
  }
}

// of the elements of a PARAMETER that is an array
constexpr s::size_t MAX_PARAM_BYTES = 1UZ << 26;

// gfortran converts a PARAMETER value between numeric types and between
// INTEGER and LOGICAL; CHARACTER only matches CHARACTER.
bool constant_convertible(TY from, TY to) {
  if (from == TY::UNKNOWN or from == to) return true;
  if (from == TY::CHARACTER or to == TY::CHARACTER) return false;
  if (from == TY::LOGICAL or to == TY::LOGICAL)
    return from == TY::INTEGER or to == TY::INTEGER;
  return true;
}

} // namespace

// Statements that declare several entities append their own nodes; true
// when the statement was a specification statement.
bool Parser::parse_specification(CmpStmt& body) {
  if (type_keyword_end(mPos) != mPos) {
    parse_type_decl(body);
    return true;
  }
  switch (peek().type) {
  case TT::IMPLICIT:
    append(body.stmts, parse_implicit());

  break; case TT::DIMENSION:
    parse_dimension(body);

  break; case TT::COMMON:
    parse_common(body);

  break; case TT::PARAMETER:
    parse_parameter(body);

  break; case TT::EQUIVALENCE:
    parse_equivalence(body);

  break; case TT::DATA:
    parse_data(body);

  break; case TT::EXTERNAL:
    append(body.stmts, parse_external());

  break; case TT::INTRINSIC:
    append(body.stmts, parse_intrinsic());

  break; case TT::SAVE:
    append(body.stmts, parse_save());

  break; case TT::INTERFACE:
    parse_interface(body);

  break; default:
    return false;
  }
  return true;
}

// ------------------------------------------------------------------
// type statements and array declarators
// ------------------------------------------------------------------

// type [*len[,]] entity {, entity} with entity name [(bounds)] [*len]
// [/values/]. gfortran takes the entity's *len only for CHARACTER, and the
// /values/ initializer as DATA.
void Parser::parse_type_decl(CmpStmt& body) {
  const Token& first = peek();
  if (is_function_header())
    error(first, "FUNCTION statement inside a program unit (missing END?)");
  mLengthAt = 0;
  FunType base = parse_type_spec(true);
  s::size_t base_length = mLengthAt;
  // only CHARACTER*len may be followed by a comma (F77 8.4.2)
  if (base.type == TY::CHARACTER and tok(mPos - 1).type != TT::CHARACTER)
    accept(TT::COMMA);
  int label = mLabel;
  do {
    const Token& name_tok = peek();
    s::string_view name = expect_name("variable name");
    s::vector<s::unique_ptr<ASTNode>> bounds;
    if (at(TT::LPAREN)) bounds = parse_bounds(name_tok, false);
    FunType type = base;
    s::size_t length_at = base_length;
    if (at(TT::STAR)) {
      if (base.type != TY::CHARACTER)
        error(peek(), "length not allowed for " +
              s::string(first.type == TT::DOUBLE
                            ? "DOUBLE COMPLEX"
                            : type_keyword(keyword_type(first.type))) +
              " entity " + quoted(name));
      ++mPos;
      mLengthAt = 0;
      type = parse_length(TY::CHARACTER, true);
      length_at = mLengthAt;
    }
    check_unit_name(name_tok, "have a type");
    Symbol& sym = mSymbols->declare(name);
    if (sym.is_param() and not same_type(sym.type, type))
      error(name_tok, "PARAMETER " + quoted(name) + " already has type " +
            type_keyword(sym.type.type));
    // the N of CHARACTER*(N) FUNCTION F(N) may repeat its type
    if (sym.typed and not sym.is_param() and
        not (sym.header and same_type(sym.type, type)))
      error(name_tok, quoted(name) + " already has a type");
    if (sym.intrinsic and not find_intrinsic(name) and
        not find_gnu_intrinsic(name))
      error(name_tok, "intrinsic subroutine " + quoted(name) + " cannot "
            "have a type");
    if (mUnit.kind == UK::SUBROUTINE and sym.external and
        mUnit.entry_names.contains(SymbolTable::key(name)))
      error(name_tok, "ENTRY name " + quoted(name) + " of a SUBROUTINE "
            "cannot have a type");
    // nodes parsed earlier hold the implicit type (gfortran: "already has
    // basic type"); with no implicit type they hold UNKNOWN
    FunType implicit = mSymbols->implicit_type(name);
    if (not sym.typed and implicit.type != TY::UNKNOWN and
        (sym.used or sym.value_arg or sym.inquired or sym.called or
         sym.stmt_func or sym.initialized) and
        not same_type(implicit, type))
      error(name_tok, quoted(name) + " already has the implicit type " +
            type_text(implicit) + " from an earlier use; declare it " +
            type_text(type) + " before that");
    sym.type = type;
    sym.typed = true;
    sym.header = false;
    note_storage(sym);
    // a non-constant length is CHARACTER*(*) to the static checks
    if (length_at != 0 and not sym.dummy)
      mUnit.deferred.push_back(Deferred{&name_tok, name, DK::AUTOMATIC});
    else if (type.varlen and length_at == 0)
      mUnit.deferred.push_back(Deferred{&name_tok, name, DK::ASSUMED_LENGTH});
    s::unique_ptr<IndexList> sizes;
    if (not bounds.empty()) {
      sizes = s::make_unique<IndexList>(release_all(s::move(bounds)));
      set_dims(name_tok, sizes->indexes);
    }
    auto decl = s::make_unique<Decl>(type, name, sizes.get(), label);
    sizes.release();
    if (length_at != 0) decl->length = reparse_length(length_at).release();
    append(body.stmts, s::move(decl));
    label = kInvalidLabel;
    if (accept(TT::SLASH)) {
      check_storage_name(name_tok, "DATA");
      sym.initialized = true;
      if (mUnit.kind == UK::BLOCK_DATA)
        mUnit.deferred.push_back(
            Deferred{&name_tok, name, DK::BLOCK_DATA_COMMON});
      s::vector<s::unique_ptr<ASTNode>> variables;
      variables.push_back(make_var(name, type).node);
      append(body.stmts,
             parse_data_values(s::move(variables), name_tok, kInvalidLabel));
    }
  } while (accept(TT::COMMA));
}

// INTEGER, REAL, DOUBLE PRECISION, DOUBLE COMPLEX, COMPLEX, LOGICAL or
// CHARACTER, with an optional *len except for the DOUBLE types.
FunType Parser::parse_type_spec(bool auto_length) {
  const Token& t = peek();
  s::size_t end = type_keyword_end(mPos);
  if (end == mPos)
    error(t, "expected a type, found '" + s::string(t.value) + "'");
  mPos = end;
  if (t.type == TT::DBLPREC and at(TT::STAR))
    error(peek(), "length not allowed for DOUBLE PRECISION");
  if (t.type == TT::DOUBLE and at(TT::STAR))
    error(peek(), "length not allowed for DOUBLE COMPLEX");
  // DOUBLE COMPLEX is COMPLEX*16 (ADR-019)
  if (t.type == TT::DOUBLE) return FunType(TY::COMPLEX, 16);
  TY type = keyword_type(t.type);
  if (accept(TT::STAR)) return parse_length(type, auto_length);
  return FunType(type);
}

// After '*': an unsigned n, or for CHARACTER also (*) or a parenthesized
// constant INTEGER expression; a negative CHARACTER length is 0 (gfortran).
FunType Parser::parse_length(TY type, bool auto_length) {
  const Token& t = peek();
  if (type == TY::CHARACTER and accept(TT::LPAREN)) {
    if (accept(TT::STAR)) {
      expect(TT::RPAREN, "')'");
      return FunType(TY::CHARACTER, VT::VARLEN);
    }
    s::size_t first = mPos;
    Expr len = parse_expr();
    expect(TT::RPAREN, "')'");
    const ASTNode* bad = not_constant(len.node.get(), t);
    if (bad != nullptr and auto_length and subprogram()) {
      // CHARACTER*(N) with N a dummy or COMMON variable (gfortran), its
      // variables checked at END; gfortran: "Expression at (1) must be of
      // INTEGER type, found REAL"
      if (len.type.type != TY::INTEGER and len.type.type != TY::UNKNOWN)
        error(t, "CHARACTER length must be INTEGER, not " +
              type_text(len.type));
      check_spec_expr(len.node.get(), t, DK::LENGTH_VAR, DK::LENGTH_VAR);
      mLengthAt = first;
      return FunType(TY::CHARACTER, VT::VARLEN);
    }
    s::optional<long long> n = const_int(len.node.get(), t);
    if (not n) n = kind_free_int(len.node.get(), t);
    if (not n and uses_arrays(*len.node) and bad != nullptr)
      error(t, "CHARACTER length: " + non_constant_reason(bad));
    if (not n)
      error(t, "CHARACTER length must be a constant INTEGER expression");
    return FunType(TY::CHARACTER, static_cast<s::size_t>(s::max(*n, 0LL)));
  }
  if (not at(TT::INT_LITERAL) or t.value.find('_') != s::string_view::npos)
    error(t, at(TT::LPAREN) ? "unsupported length specification"
                            : "expected a length after '*'");
  s::size_t len = leading_number(t.value);
  if (len > INT32_MAX)
    error(t, "integer constant " + s::string(t.value) +
          " is too big for INTEGER*4");
  ++mPos;
  if (type == TY::CHARACTER) return FunType(TY::CHARACTER, len);
  s::optional<FunType> sized = sized_type(type, len);
  if (not sized)
    error(t, "unsupported kind " + s::string(type_keyword(type)) + "*" +
          s::to_string(len));
  return *sized;
}

// The length expression starting at token first, parsed again: every
// entity of CHARACTER*(N) A, B owns its own copy.
s::unique_ptr<ASTNode> Parser::reparse_length(s::size_t first) {
  s::size_t pos = mPos;
  mPos = first;
  s::unique_ptr<ASTNode> length = parse_expr().node;
  mPos = pos;
  return length;
}

// ( [lower:]upper {, [lower:]upper} ) of the array named by name, as Bound
// nodes. '*' may only be the last upper bound, of a dummy argument.
s::vector<s::unique_ptr<ASTNode>> Parser::parse_bounds(
    const Token& name,
    bool common)
{
  expect(TT::LPAREN, "'('");
  s::vector<s::unique_ptr<ASTNode>> dims;
  bool assumed = false;
  auto bound = [&]() -> s::unique_ptr<ASTNode> {
    s::size_t next = mPos + 1;
    if (at(TT::STAR) and (tok(next).type == TT::RPAREN or
                          tok(next).type == TT::COMMA or
                          tok(next).type == TT::COLON)) {
      ++mPos;
      return s::make_unique<Star>();
    }
    const Token& start = peek();
    Expr e = parse_expr();
    if (e.type.type != TY::INTEGER and e.type.type != TY::UNKNOWN)
      error(start, "bounds of array " + quoted(name.value) +
            " must be INTEGER");
    check_bound(e.node.get(), name, common);
    return s::move(e.node);
  };
  do {
    if (assumed)
      error(peek(), "'*' may only be the upper bound of the last dimension");
    const Token& start = peek();
    s::unique_ptr<ASTNode> lower;
    s::unique_ptr<ASTNode> upper = bound();
    if (accept(TT::COLON)) {
      if (dynamic_cast<Star*>(upper.get()) != nullptr)
        error(start, "'*' may only be the upper bound of the last dimension");
      lower = s::move(upper);
      upper = bound();
    }
    assumed = dynamic_cast<Star*>(upper.get()) != nullptr;
    auto dim = s::make_unique<Bound>(lower.get(), upper.get());
    lower.release();
    upper.release();
    dims.push_back(s::move(dim));
  } while (accept(TT::COMMA));
  expect(TT::RPAREN, "')'");
  if (dims.size() > MAX_RANK)
    error(name, "array " + quoted(name.value) + " has more than " +
          s::to_string(MAX_RANK) + " dimensions");
  auto sym = mSymbols->find(name.value);
  if (assumed and not (sym and sym->get().dummy)) {
    if (not subprogram()) assumed_size_error(name);
    mUnit.deferred.push_back(Deferred{&name, name.value, DK::ASSUMED_SIZE});
  }
  return dims;
}

void Parser::assumed_size_error(const Token& name) const {
  error(name, "assumed-size array " + quoted(name.value) +
        " must be a dummy argument");
}

// A non-constant bound makes an adjustable (dummy) or automatic (local)
// array, which gfortran accepts in subprograms when the bound's variables
// are dummy arguments or COMMON variables, checked at END.
void Parser::check_bound(
    const ASTNode* bound,
    const Token& name,
    bool common)
{
  const ASTNode* bad = not_constant(bound, name);
  if (bad == nullptr) {
    // folding reports division by zero (gfortran: "Division by zero")
    check_constants(bound, name, true);
    bound_value(bound, name);
    return;
  }
  if (uses_arrays(*bound) and find_no_param(bound) == nullptr)
    error(name, "a bound of array " + quoted(name.value) + ": " +
          non_constant_reason(bad));
  if (common)
    error(name, "array " + quoted(name.value) +
          " in COMMON must have constant bounds");
  if (not subprogram())
    error(name, "array " + quoted(name.value) +
          " has non-constant bounds outside a subprogram");
  check_spec_expr(bound, name, DK::BOUND_VAR, DK::BOUND_ARG);
}

// The variables of a non-constant array bound or CHARACTER length are
// checked at END: as own, those in the arguments of an intrinsic, which may
// have another type than INTEGER, as argument. gfortran: "Specification
// function 'nf' at (1) must be PURE" for any other function.
void Parser::check_spec_expr(
    const ASTNode* expr,
    const Token& at,
    DK own,
    DK argument)
{
  uset<const ASTNode*> bound = loop_variables(expr);
  s::vector<s::pair<const ASTNode*, DK>> todo{{expr, own}};
  while (not todo.empty()) {
    auto [node, kind] = todo.back();
    todo.pop_back();
    if (bound.contains(node)) continue;
    s::string_view var;
    if (auto* v = dynamic_cast<const Var*>(node)) {
      var = v->name;
    } else if (auto* i = dynamic_cast<const Indexing*>(node)) {
      var = i->variable->name;
    } else if (auto* c = dynamic_cast<const Call*>(node)) {
      auto intrinsic = any_intrinsic_of(c->name, resolve(c->name));
      if (not intrinsic)
        error(at, (own == DK::BOUND_VAR ? "array bound: "
                                        : "CHARACTER length: ") +
              quoted(c->name) + " is not an intrinsic function");
      // SIZE([(I, I=1, N)]) depends on N
      if (intrinsic->get().inquiry and constructor_loops(c).empty()) continue;
      kind = argument;
    }
    if (auto sym = mSymbols->find(var);
        not var.empty() and not (sym and sym->get().is_param()))
      mUnit.deferred.push_back(Deferred{&at, var, kind});
    s::vector<const ASTNode*> next = operands(node);
    for (s::size_t i = next.size(); i-- > 0;)
      if (next[i] != nullptr) todo.emplace_back(next[i], kind);
  }
}

// A name gets its bounds from one statement only.
void Parser::set_dims(const Token& name, const s::vector<ASTNode*>& dims) {
  check_unit_name(name, "be an array");
  Symbol& sym = mSymbols->declare(name.value);
  if (sym.is_array())
    error(name, quoted(name.value) + " is already dimensioned");
  // gfortran: "DATA array must be specified in a previous declaration"
  if (sym.used or sym.called or sym.stmt_func or sym.initialized)
    error(name, quoted(name.value) + " is used before as a scalar or "
          "function; dimension it before its first use");
  if (sym.is_param())
    error(name, "PARAMETER " + quoted(name.value) + " cannot be an array");
  if (sym.external or sym.intrinsic)
    error(name, "procedure " + quoted(name.value) + " cannot be an array");
  sym.dims = &dims;
  forget_bounds(name.value);
  note_storage(sym);
  note_untyped(name, name.value);
}

// DIMENSION name(bounds) {, name(bounds)}
void Parser::parse_dimension(CmpStmt& body) {
  ++mPos;
  int label = mLabel;
  do {
    const Token& name_tok = peek();
    s::string_view name = expect_name("array name");
    if (not at(TT::LPAREN))
      error(name_tok, "DIMENSION needs bounds for " + quoted(name));
    s::vector<s::unique_ptr<ASTNode>> bounds = parse_bounds(name_tok, false);
    auto node = s::make_unique<Dimension>(
        name, release_all(s::move(bounds)), label);
    set_dims(name_tok, node->dimensions);
    append(body.stmts, s::move(node));
    label = kInvalidLabel;
  } while (accept(TT::COMMA));
}

// INTERFACE [name] {body} END INTERFACE [name] (Fortran 90, ADR-036).
// Each body is a FUNCTION or SUBROUTINE header, specification statements
// and END [FUNCTION | SUBROUTINE [name]], parsed as a unit of its own; the
// enclosing unit's state is set aside meanwhile. The statement ends at END
// INTERFACE, which carries no label.
void Parser::parse_interface(CmpStmt& body) {
  const Token& start = peek();
  int label = mLabel;
  ++mPos;
  s::string_view name;
  if (mPos < mEnd) name = expect_name("generic interface name");
  end_statement();
  auto node = s::make_unique<Interface>(name, label);
  UnitState outer = s::move(mUnit);
  SymbolTable* outer_symbols = mSymbols;
  mInterface = true;
  while (true) {
    if (not next_statement())
      error(start, "INTERFACE without END INTERFACE");
    if (at(TT::END) and mPos + 1 < mEnd and
        tok(mPos + 1).type == TT::INTERFACE)
      break;
    if (not at_unit_header() or at(TT::PROGRAM) or at(TT::BLOCKDATA))
      error(peek(), "expected a FUNCTION or SUBROUTINE interface body or "
            "END INTERFACE");
    append(node->bodies, parse_unit());
  }
  mInterface = false;
  mUnit = s::move(outer);
  mSymbols = outer_symbols;
  const Token& end = peek();
  if (mLabel != kInvalidLabel)
    error(end, "END INTERFACE cannot have a statement label");
  mPos += 2;
  if (mPos < mEnd) {
    const Token& end_name = peek();
    s::string_view closing = expect_name("generic interface name");
    if (not same_name(closing, name))
      error(end_name, "END INTERFACE " + quoted(closing) + " does not match "
            "INTERFACE " + (name.empty() ? s::string("without a name")
                                         : quoted(name)));
  }
  mLabel = label;
  declare_interface(*node, start);
  append(body.stmts, s::move(node));
}

// The bodies' names become EXTERNAL procedures of the enclosing unit,
// functions with their result types, which no type statement may repeat
// (gfortran: "already has basic type"); a generic name is a procedure too,
// typed when all its functions agree (it may also be the name of one).
void Parser::declare_interface(const Interface& node, const Token& at) {
  s::optional<FunType> generic;
  bool agree = true;
  bool generic_is_body = false;
  auto declare = [&](s::string_view name) -> Symbol& {
    Symbol& sym = mSymbols->declare(name);
    if (sym.typed or sym.external or sym.intrinsic or sym.is_array() or
        sym.is_param() or sym.in_common or sym.stmt_func or sym.used or
        sym.called)
      error(at, quoted(name) + " is already declared or used and cannot "
            "have an interface");
    sym.external = true;
    return sym;
  };
  for (const ASTNode* unit : node.bodies) {
    auto* f = dynamic_cast<const Function*>(unit);
    s::string_view name = f != nullptr ? f->name
                                       : static_cast<const Sub*>(unit)->name;
    generic_is_body = generic_is_body or same_name(name, node.name);
    Symbol& sym = declare(name);
    sym.sub_ref = f == nullptr;
    if (f == nullptr) continue;
    sym.func_ref = true;
    sym.type = f->return_type;
    sym.typed = true;
    sym.explicit_length =
        f->length != nullptr or
        s::any_of(f->body.stmts.begin(), f->body.stmts.end(),
                  [&](const ASTNode* stmt) {
                    auto* decl = dynamic_cast<const Decl*>(stmt);
                    return decl != nullptr and decl->length != nullptr and
                           same_name(decl->name, name);
                  });
    if (generic and not same_type(*generic, f->return_type)) agree = false;
    generic = f->return_type;
  }
  if (node.name.empty()) return;
  if (not agree) mSymbols->declare(node.name).overloaded = true;
  if (generic_is_body) return;
  Symbol& sym = declare(node.name);
  sym.func_ref = generic.has_value();
  sym.sub_ref = not generic and not node.bodies.empty();
  if (generic and agree) {
    sym.type = *generic;
    sym.typed = true;
  }
}

// ------------------------------------------------------------------
// COMMON, PARAMETER, EQUIVALENCE, EXTERNAL, INTRINSIC, SAVE
// ------------------------------------------------------------------

// PARAMETERs, dummy arguments and procedures have no storage of their own:
// they cannot be in DATA, EQUIVALENCE or COMMON.
void Parser::check_storage_name(const Token& name, s::string_view stmt) const {
  check_unit_name(name, "appear in " + s::string(stmt), true);
  auto sym = mSymbols->find(name.value);
  if (not sym) return;
  const Symbol& entry = sym->get();
  if (entry.is_param())
    error(name, "PARAMETER " + quoted(name.value) + " cannot appear in " +
          s::string(stmt));
  if (entry.dummy)
    error(name, "dummy argument " + quoted(name.value) +
          " cannot appear in " + s::string(stmt));
  if (entry.is_procedure())
    error(name, "procedure " + quoted(name.value) + " cannot appear in " +
          s::string(stmt));
}

// COMMON [/[block]/] list {[,] /[block]/ list}; // and // name blank
// common. A list entity is name [(bounds)]; its bounds become a Dimension
// node before the block's Common node.
void Parser::parse_common(CmpStmt& body) {
  const Token& start = peek();
  ++mPos;
  if (mPos == mEnd) error(start, "expected a COMMON list");
  int label = mLabel;
  bool first = true;
  while (mPos < mEnd) {
    s::string_view block;
    if (accept(TT::SLASH)) {
      if (not at(TT::SLASH)) {
        const Token& block_tok = peek();
        block = expect_name("COMMON block name");
        add_global_name(block, block_tok, nullptr);
        // gfortran: "COMMON block 'q' at (1) cannot have the EXTERNAL
        // attribute" (a SUBROUTINE's ENTRY name is a global name conflict),
        // "COMMON block 'sin' at (1) is also an intrinsic procedure"
        auto sym = mSymbols->find(block);
        if (sym and sym->get().external and
            not mUnit.entry_names.contains(SymbolTable::key(block)))
          error(block_tok, "COMMON block /" + SymbolTable::key(block) +
                "/ cannot have the EXTERNAL attribute");
        if (sym and sym->get().intrinsic)
          error(block_tok, "COMMON block /" + SymbolTable::key(block) +
                "/ is also an intrinsic procedure");
      }
      expect(TT::SLASH, "'/'");
    } else if (not accept(TT::DSLASH) and not first) {
      unexpected(peek());
    }
    first = false;
    mUnit.common_blocks.insert(SymbolTable::key(block));
    mUnit.storage_changed = true;
    s::vector<s::string_view> names;
    do {
      const Token& name_tok = peek();
      s::string_view name = expect_name("variable name");
      check_storage_name(name_tok, "COMMON");
      if (at(TT::LPAREN)) {
        s::vector<s::unique_ptr<ASTNode>> bounds =
            parse_bounds(name_tok, true);
        auto dim = s::make_unique<Dimension>(
            name, release_all(s::move(bounds)), label);
        set_dims(name_tok, dim->dimensions);
        append(body.stmts, s::move(dim));
        label = kInvalidLabel;
      }
      Symbol& sym = mSymbols->declare(name);
      if (sym.in_common)
        error(name_tok, quoted(name) + " is already in a COMMON block");
      if (sym.saved)
        error(name_tok, "saved variable " + quoted(name) +
              " cannot be in COMMON");
      sym.in_common = true;
      note_specified(name_tok, name);
      names.push_back(name);
    } while (accept(TT::COMMA) and not at(TT::SLASH) and not at(TT::DSLASH));
    append(body.stmts, s::make_unique<Common>(block, s::move(names), label));
    label = kInvalidLabel;
  }
}

// PARAMETER (name = constant-expr {, name = constant-expr}). The constant
// takes the name's declared or current implicit type; the value may use
// earlier constants and intrinsic functions of constants (gfortran).
void Parser::parse_parameter(CmpStmt& body) {
  ++mPos;
  int label = mLabel;
  expect(TT::LPAREN, "'('");
  do {
    const Token& name_tok = peek();
    s::string_view name = expect_name("constant name");
    check_unit_name(name_tok, "be a PARAMETER", true);
    expect(TT::EQUALS, "'='");
    mParamValue = true;
    Expr value = parse_expr();
    mParamValue = false;
    Symbol& sym = mSymbols->declare(name);
    if (sym.is_param())
      error(name_tok, quoted(name) + " is already a PARAMETER");
    if (sym.dummy or sym.used or sym.in_common or
        sym.saved or sym.initialized or sym.equivalenced or
        sym.is_procedure())
      error(name_tok, "PARAMETER " + quoted(name) + " must not be " +
            (sym.dummy ? "a dummy argument" : sym.in_common
             ? "a COMMON variable"
             : sym.initialized ? "a variable in DATA"
             : sym.is_procedure() ? "a procedure" : "a variable"));
    const ASTNode* bad = not_constant(value.node.get(), name_tok);
    if (bad != nullptr and not sym.is_array())
      error(name_tok, "PARAMETER " + quoted(name) + ": " +
            non_constant_reason(bad));
    FunType type = sym.typed ? sym.type : mSymbols->implicit_type(name);
    if (type.type == TY::UNKNOWN)
      error(name_tok, "PARAMETER " + quoted(name) + " has no type");
    // gfortran takes a Hollerith constant for any type (PARAMETER (I =
    // 2HAB)), as in an assignment
    bool hollerith = is_hollerith(value.node.get());
    if (not hollerith and
        not constant_convertible(value.type.type, type.type)) {
      s::string from = type_keyword(value.type.type);
      error(name_tok, "PARAMETER " + quoted(name) + " of type " +
            type_keyword(type.type) + " cannot have " +
            (from.front() == 'I' ? "an " : "a ") + from + " value");
    }
    if (type.varlen and value.type.type == TY::CHARACTER and
        not value.type.varlen)
      type = value.type;
    // fold the value once, converted to the constant's type; references
    // use the cached value
    s::optional<long long> int_value;
    bool any_kind = false;
    s::optional<double> real_value;
    s::optional<double> imag_value;
    s::shared_ptr<const ConstantArray> array;
    if (sym.is_array()) {
      array = param_array(name_tok, *sym.dims, *value.node, type);
      type = array->type;
    } else if (hollerith and type.type != TY::CHARACTER) {
      // its characters as the bytes of the value, blank padded
      unsigned long long bits = hollerith_bits(
          static_cast<const Lit*>(value.node.get())->value,
          s::min<s::size_t>(type.size, 8));
      if (type.type == TY::INTEGER)
        int_value = sign_extended(bits, type.size);
      else if (type.type == TY::REAL and type.size == 4)
        real_value = s::bit_cast<float>(static_cast<s::uint32_t>(bits));
      else if (type.type == TY::DOUBLE)
        real_value = s::bit_cast<double>(bits);
    } else if (type.type == TY::INTEGER) {
      s::string range = " exceeds the range of INTEGER*" +
                        s::to_string(type.size);
      mAnyKind = false;
      int_value = const_int(value.node.get(), name_tok);
      if (not int_value) int_value = kind_free_int(value.node.get(), name_tok);
      any_kind = int_value and mAnyKind;
      if (int_value and value.type.size != type.size and
          not fits_integer_kind(*int_value, type.size))
        error(name_tok, "PARAMETER " + quoted(name) + " value " +
              s::to_string(*int_value) + range);
      // a REAL value is truncated (gfortran: "Arithmetic overflow
      // converting REAL(4) to INTEGER(2)"), an infinity accepted
      s::optional<s::complex<double>> r =
          int_value ? s::nullopt : const_complex(value.node.get(), name_tok);
      if (r and s::isfinite(r->real())) {
        int_value = truncated(r->real(), type.size);
        if (not int_value)
          error(name_tok, "PARAMETER " + quoted(name) + " value" + range);
      }
    } else if (type.type == TY::REAL or type.type == TY::DOUBLE or
               type.type == TY::COMPLEX) {
      // gfortran: "Arithmetic overflow converting REAL(8) to REAL(4)"
      check_const_range(value.node.get(), type, name_tok,
                        "PARAMETER " + quoted(name));
      if (auto z = const_complex(value.node.get(), name_tok)) {
        bool single = type.type == TY::REAL ? type.size == 4 : type.size == 8;
        if (type.type == TY::DOUBLE) single = false;
        real_value = single ? to_float(z->real()) : z->real();
        if (type.type == TY::COMPLEX)
          imag_value = single ? to_float(z->imag()) : z->imag();
      }
    }
    if (array == nullptr)
      check_constants(value.node.get(), name_tok, false);
    if (not sym.typed) mUnit.implicit_params.push_back(name);
    auto node = s::make_unique<Param>(name, value.node.get(), type, label);
    value.node.release();
    node->int_value = int_value;
    node->any_kind = any_kind;
    node->real_value = real_value;
    node->imag_value = imag_value;
    node->array = s::move(array);
    sym.param = node.get();
    forget_bounds(name);
    sym.type = type;
    sym.typed = true;
    // folded now, when the PARAMETERs it names are folded already: at its
    // first use, a chain of 50000 PARAMETERs would recurse once per link
    if (type.type == TY::CHARACTER and node->array == nullptr)
      param_chars(*node);
    append(body.stmts, s::move(node));
    label = kInvalidLabel;
  } while (accept(TT::COMMA));
  expect(TT::RPAREN, "')'");
}

// The value of the PARAMETER name, an array with these bounds, whose type is
// type or, for CHARACTER*(*), that of the value: an array with the same shape,
// or a scalar for all elements (ADR-064).
s::shared_ptr<const ConstantArray> Parser::param_array(
    const Token& name,
    const s::vector<ASTNode*>& dims,
    const ASTNode& value,
    FunType type) const
{
  s::string what = "PARAMETER " + quoted(name.value);
  s::vector<ConstantArray::Dim> shape;
  long long count = 1;
  for (const ASTNode* dim : dims) {
    auto* bound = static_cast<const Bound*>(dim);
    s::optional<long long> lower = bound_value(bound->lower, name);
    s::optional<long long> upper =
        dynamic_cast<const Star*>(bound->upper) != nullptr
            ? s::nullopt : bound_value(bound->upper, name);
    if (not lower or not upper)
      error(name, "the bounds of " + what + " must be constant");
    // an extent past 64 bits is too large, too
    long long size = extent(*lower, *upper).value_or(LLONG_MAX);
    if (size == 0 or count == 0) count = 0;
    else if (__builtin_mul_overflow(count, size, &count)) count = LLONG_MAX;
    shape.push_back(ConstantArray::Dim{*lower, *upper});
  }
  s::optional<ConstantArray> given;
  try {
    given = constant_array(
        value,
        constant_env(name, [](s::string_view) { return s::nullopt; }), type);
  } catch (const compile_error& e) {
    error(name, what + ": " + e.what());
  }
  if (not given) {
    const ASTNode* bad = not_constant(&value, name);
    error(name, what + ": " + (bad != nullptr
                                   ? non_constant_reason(bad)
                                   : s::string("its value is not known")));
  }
  bool scalar = given->dims.empty();
  auto sizes = [](const s::vector<ConstantArray::Dim>& all) {
    s::string text;
    for (auto [lower, upper] : all)
      text += (text.empty() ? "" : ",") +
              s::to_string(extent(lower, upper).value_or(LLONG_MAX));
    return "(" + text + ")";
  };
  if (not scalar and sizes(shape) != sizes(given->dims))
    error(name, what + " has the shape " + sizes(shape) + ", its value " +
          sizes(given->dims));
  bool cut = type.type == TY::CHARACTER and not type.varlen;
  if (static_cast<unsigned long long>(count) >
      MAX_PARAM_BYTES / s::max<s::size_t>(cut ? type.size : given->type.size,
                                          1))
    error(name, what + " takes more than " + s::to_string(MAX_PARAM_BYTES) +
          " bytes");
  auto array = s::make_shared<ConstantArray>(s::move(*given));
  array->dims = s::move(shape);
  s::size_t size = array->type.size;
  if (cut) {
    // each is padded or cut
    s::vector<char> bytes(array->count * type.size, ' ');
    for (s::size_t i = 0; i < array->count; ++i)
      s::copy_n(array->bytes.begin() + static_cast<s::ptrdiff_t>(i * size),
                s::min(size, type.size),
                bytes.begin() + static_cast<s::ptrdiff_t>(i * type.size));
    array->bytes = s::move(bytes);
    array->type = type;
    size = type.size;
  }
  if (not scalar) return array;
  auto all = static_cast<s::size_t>(count);
  s::vector<char> element = s::move(array->bytes);
  array->bytes.resize(all * size);
  for (s::size_t i = 0; i < array->bytes.size(); i += size)
    s::ranges::copy(element, array->bytes.begin() +
                                 static_cast<s::ptrdiff_t>(i));
  array->count = all;
  return array;
}

// EQUIVALENCE (item, item {, item}) {, (...)}; subscripts and substring
// bounds must be constant.
void Parser::parse_equivalence(CmpStmt& body) {
  ++mPos;
  int label = mLabel;
  do {
    const Token& open = peek();
    expect(TT::LPAREN, "'('");
    s::vector<s::unique_ptr<ASTNode>> items;
    do {
      const Token& item_tok = peek();
      Expr item = parse_designator(false);
      for (const ASTNode* sub : subscripts(item.node.get()))
        if (const ASTNode* bad = not_constant(sub, item_tok))
          error(item_tok, "EQUIVALENCE subscript: " +
                non_constant_reason(bad));
      items.push_back(s::move(item.node));
    } while (accept(TT::COMMA));
    expect(TT::RPAREN, "')'");
    if (items.size() < 2)
      error(open, "an EQUIVALENCE group needs at least two items");
    auto node = s::make_unique<Equivalence>(release_all(s::move(items)), label);
    mUnit.equivalences.push_back(PendingEquivalence{open, node.get()});
    mUnit.storage_changed = true;
    append(body.stmts, s::move(node));
    label = kInvalidLabel;
  } while (accept(TT::COMMA));
}

// name [(subscripts)] [(substring)] of a DATA or EQUIVALENCE list. In
// EQUIVALENCE (data false) a later statement may dimension the name.
Expr Parser::parse_designator(bool data) {
  const Token& name_tok = peek();
  s::string_view name = expect_name("variable name");
  check_storage_name(name_tok, data ? "DATA" : "EQUIVALENCE");
  NameInfo info = resolve(name);
  Expr target = make_var(name, info.type);
  if (at(TT::LPAREN) and
      ((data and info.is_array) or not group_has_colon(mPos))) {
    if (data and not info.is_array)
      error(name_tok, quoted(name) + " is not an array");
    target = parse_array_element(name, info.type, info.param);
  }
  if (at(TT::LPAREN)) target = parse_substring(s::move(target), not data);
  Symbol& sym = mSymbols->declare(name);
  note_specified(name_tok, name);
  if (not data) sym.equivalenced = true;
  if (data) {
    sym.initialized = true;
    if (mUnit.kind == UK::BLOCK_DATA)
      mUnit.deferred.push_back(
          Deferred{&name_tok, name, DK::BLOCK_DATA_COMMON});
  }
  return target;
}

// IMPLICIT NONE, or IMPLICIT type (range {, range}) {, type (...)} with
// range letter[-letter]. Each letter is typed once per unit, and IMPLICIT
// must come before every specification statement except PARAMETER, whose
// implicitly typed constants it must not retype.
s::unique_ptr<ASTNode> Parser::parse_implicit() {
  const Token& start = peek();
  ++mPos;
  if (not mUnit.implicit_open)
    error(start, "IMPLICIT must precede all other specification statements "
          "except PARAMETER");
  if (mUnit.implicit_none) error(start, "IMPLICIT after IMPLICIT NONE");
  if (at(TT::NONE) and mPos + 1 == mEnd) {
    if (mUnit.implicit_letters != 0)
      error(start, "IMPLICIT NONE after an IMPLICIT type");
    ++mPos;
    mSymbols->set_implicit('A', 'Z', s::nullopt);
    mUnit.implicit_none = true;
    return s::make_unique<Implicit>(s::vector<ImplicitSpec>{}, true, mLabel);
  }
  auto letter = [&]() {
    const Token& t = peek();
    if (not at(TT::IDENTIFIER) or t.value.size() != 1 or
        not s::isalpha(static_cast<unsigned char>(t.value[0])))
      error(t, "expected a letter, found " +
            (mPos < mEnd ? quoted(t.value) : s::string("end of statement")));
    ++mPos;
    return static_cast<char>(s::toupper(static_cast<unsigned char>(
        t.value[0])));
  };
  auto node = s::make_unique<Implicit>(s::vector<ImplicitSpec>{}, false,
                                       mLabel);
  s::vector<ImplicitSpec>& specs = node->specs;
  do {
    mLengthAt = 0;
    FunType type = parse_type_spec(true);
    s::size_t length_at = mLengthAt;
    expect(TT::LPAREN, "'('");
    do {
      const Token& t = peek();
      char first = letter();
      char last = accept(TT::MINUS) ? letter() : first;
      if (last < first)
        error(t, "letter range " + s::string(1, first) + "-" +
              s::string(1, last) + " is not in alphabetical order");
      for (char c = first; c <= last; ++c) {
        s::uint32_t bit = 1u << static_cast<unsigned>(c - 'A');
        if ((mUnit.implicit_letters & bit) != 0)
          error(t, "letter '" + s::string(1, c) +
                "' already has an IMPLICIT type");
        mUnit.implicit_letters |= bit;
      }
      specs.push_back(ImplicitSpec{type, first, last});
      if (length_at != 0)
        node->lengths.push_back(reparse_length(length_at).release());
    } while (accept(TT::COMMA));
    expect(TT::RPAREN, "')'");
  } while (accept(TT::COMMA));
  for (const ImplicitSpec& spec : specs)
    mSymbols->set_implicit(spec.first, spec.last, spec.type);
  for (s::string_view name : mUnit.implicit_params)
    if (not same_type(mSymbols->implicit_type(name),
                      mSymbols->find(name)->get().type))
      error(start, "IMPLICIT changes the type of PARAMETER " + quoted(name));
  return node;
}

// EXTERNAL name {, name}: the names are procedures, never intrinsics.
s::unique_ptr<ASTNode> Parser::parse_external() {
  ++mPos;
  s::vector<s::string_view> names;
  do {
    const Token& name_tok = peek();
    s::string_view name = expect_name("procedure name");
    check_unit_name(name_tok, "be EXTERNAL", true);
    Symbol& sym = mSymbols->declare(name);
    if (sym.external) error(name_tok, "duplicate EXTERNAL " + quoted(name));
    if (sym.intrinsic)
      error(name_tok, quoted(name) + " is already declared INTRINSIC");
    if (sym.is_param() or sym.is_variable())
      error(name_tok, quoted(name) + " cannot be EXTERNAL");
    if (mUnit.common_blocks.contains(SymbolTable::key(name)))
      error(name_tok, "COMMON block /" + SymbolTable::key(name) +
            "/ cannot have the EXTERNAL attribute");
    sym.external = true;
    names.push_back(name);
  } while (accept(TT::COMMA));
  return s::make_unique<External>(s::move(names), mLabel);
}

// INTRINSIC name {, name}: each an intrinsic function or subroutine, the
// extension ones (IAND, ETIME) included.
s::unique_ptr<ASTNode> Parser::parse_intrinsic() {
  ++mPos;
  s::vector<s::string_view> names;
  do {
    const Token& name_tok = peek();
    s::string_view name = expect_name("intrinsic function name");
    bool function = find_intrinsic(name) or find_gnu_intrinsic(name);
    if (not function and not is_gnu_intrinsic_subroutine(name))
      error(name_tok, quoted(name) + " is not an intrinsic function");
    Symbol& sym = mSymbols->declare(name);
    if (sym.intrinsic) error(name_tok, "duplicate INTRINSIC " + quoted(name));
    if (sym.external)
      error(name_tok, quoted(name) + " is already declared EXTERNAL");
    if (sym.is_param() or sym.is_variable())
      error(name_tok, quoted(name) + " cannot be INTRINSIC");
    if (mUnit.common_blocks.contains(SymbolTable::key(name)))
      error(name_tok, "COMMON block /" + SymbolTable::key(name) +
            "/ is also an intrinsic procedure");
    // gfortran: "Intrinsic subroutine 'exit' at (1) shall not have a type"
    if (not function and (sym.typed or sym.func_ref))
      error(name_tok, "intrinsic subroutine " + quoted(name) + " cannot "
            "have a type or be referenced as a function");
    sym.intrinsic = true;
    names.push_back(name);
  } while (accept(TT::COMMA));
  return s::make_unique<Intrinsic>(s::move(names), mLabel);
}

// SAVE [item {, item}] with item a name or /block/; a bare SAVE saves all.
// A COMMON variable is saved through its block; the block must exist by
// END.
s::unique_ptr<ASTNode> Parser::parse_save() {
  ++mPos;
  s::vector<s::string_view> variables;
  s::vector<s::string_view> blocks;
  if (mPos == mEnd)
    return s::make_unique<Save>(s::move(variables), s::move(blocks), mLabel);
  do {
    if (accept(TT::SLASH)) {
      const Token& block_tok = peek();
      s::string_view block = expect_name("COMMON block name");
      expect(TT::SLASH, "'/'");
      mUnit.deferred.push_back(Deferred{&block_tok, block, DK::SAVED_BLOCK});
      blocks.push_back(block);
    } else {
      const Token& name_tok = peek();
      s::string_view name = expect_name("variable name");
      check_unit_name(name_tok, "be saved", true);
      Symbol& sym = mSymbols->declare(name);
      if (sym.dummy or sym.in_common or sym.is_param() or sym.is_procedure())
        error(name_tok, (sym.dummy ? "dummy argument "
                         : sym.in_common ? "COMMON variable "
                         : sym.is_param() ? "PARAMETER " : "procedure ") +
              quoted(name) + " cannot be saved");
      sym.saved = true;
      mUnit.deferred.push_back(Deferred{&name_tok, name, DK::SAVED_NAME});
      note_specified(name_tok, name);
      variables.push_back(name);
    }
  } while (accept(TT::COMMA));
  return s::make_unique<Save>(s::move(variables), s::move(blocks), mLabel);
}

// ------------------------------------------------------------------
// DATA
// ------------------------------------------------------------------

// DATA nlist /clist/ {[,] nlist /clist/}; one Data node per pair.
void Parser::parse_data(CmpStmt& body) {
  ++mPos;
  int label = mLabel;
  do {
    const Token& start = peek();
    s::vector<s::unique_ptr<ASTNode>> variables;
    do {
      variables.push_back(parse_data_object());
    } while (accept(TT::COMMA));
    expect(TT::SLASH, "'/'");
    append(body.stmts, parse_data_values(s::move(variables), start, label));
    label = kInvalidLabel;
    if (accept(TT::COMMA) and mPos == mEnd) unexpected(peek());
  } while (mPos < mEnd);
}

s::unique_ptr<ASTNode> Parser::parse_data_object() {
  if (at(TT::LPAREN))
    return parse_implied_do(&Parser::parse_data_object, LL::DATA);
  return parse_designator(true).node;
}

// ( item {, item}, name = first, last [, step] ); item parses one list item
// (DATA, I/O or an array constructor). An I/O implied DO variable may be
// INTEGER, REAL or DOUBLE PRECISION (gfortran -std=legacy), not an active DO
// variable, and its limits are any such expressions with a step that is not a
// constant zero. That of an array constructor and its limits are INTEGER; it
// may be a DO variable, which keeps its value.
s::unique_ptr<ASTNode> Parser::parse_implied_do(
    s::unique_ptr<ASTNode> (Parser::*item)(),
    LL list)
{
  bool io = list == LL::IO;
  bool array = list == LL::ARRAY;
  s::size_t loops = mLoopVars.size();
  const Token& open = peek();
  NestingGuard guard(*this, open, "implied DO list");
  expect(TT::LPAREN, "'('");
  s::vector<s::unique_ptr<ASTNode>> items;
  while (not (is_name(peek().type) and tok(mPos + 1).type == TT::EQUALS)) {
    items.push_back((this->*item)());
    expect(TT::COMMA, "','");
  }
  if (items.empty()) error(open, "implied DO list without items");
  const Token& var_tok = peek();
  mPos += 2;
  check_unit_name(var_tok, "be an implied DO variable");
  NameInfo info = resolve(var_tok.value);
  note_use(var_tok.value);
  FunType type = info.type;
  if (io or array) {
    if (info.param or info.procedure or info.stmt_func or info.is_array)
      error(var_tok, "implied DO variable " + quoted(var_tok.value) +
            " must be a scalar variable");
    check_typed(var_tok, type);
  }
  if (not io and type.type != TY::INTEGER)
    error(var_tok, "implied DO variable " + quoted(var_tok.value) +
          " must be INTEGER");
  if (io) {
    if (not real_or_integer(type.type) or type.type == TY::UNKNOWN)
      error(var_tok, "implied DO variable " + quoted(var_tok.value) +
            " must be INTEGER, REAL or DOUBLE PRECISION");
    check_not_do_var(var_tok.value, var_tok, "an implied DO");
  }
  if (array) check_loop_var(var_tok, loops);
  auto limit = [&]() {
    const Token& start = peek();
    s::size_t inner = mLoopVars.size();
    Expr e = parse_expr();
    mLoopVars.resize(inner);
    mItemDepth = s::max(mItemDepth, e.depth);
    if (io and not real_or_integer(e.type.type))
      error(start, "implied DO limits must be INTEGER, REAL or DOUBLE "
            "PRECISION, not " + type_text(e.type));
    // gfortran: "End expression in DO loop at (1) must be INTEGER"
    if (not io and e.type.type != TY::INTEGER and e.type.type != TY::UNKNOWN)
      error(start, s::string("implied DO limits in ") +
            (array ? "an array constructor" : "DATA") +
            " must be INTEGER, not " + type_text(e.type));
    return e;
  };
  s::unique_ptr<ASTNode> variable = make_var(var_tok.value, type).node;
  s::unique_ptr<ASTNode> first = limit().node;
  expect(TT::COMMA, "','");
  s::unique_ptr<ASTNode> last = limit().node;
  s::unique_ptr<ASTNode> step;
  if (accept(TT::COMMA)) {
    const Token& start = peek();
    Expr e = limit();
    bool zero = list != LL::DATA and
                (e.type.type == TY::INTEGER
                     ? const_int(e.node.get(), start) == 0LL
                     : const_real(e.node.get(), start) == 0.0);
    if (zero) error(start, "step of an implied DO cannot be zero");
    step = s::move(e.node);
  }
  expect(TT::RPAREN, "')'");
  auto node = s::make_unique<ImpliedDo>(
      release_all(s::move(items)), variable.get(), first.get(), last.get(),
      step.get());
  variable.release();
  first.release();
  last.release();
  step.release();
  return node;
}

// The value list after the opening '/', up to and including the closing
// one: [r*]constant {, [r*]constant} with r an unsigned INTEGER or a
// PARAMETER; check_data_lists then checks the lists against each other.
s::unique_ptr<ASTNode> Parser::parse_data_values(
    s::vector<s::unique_ptr<ASTNode>> variables,
    const Token& start,
    int label)
{
  s::vector<s::unique_ptr<ASTNode>> values;
  do {
    const Token& t = peek();
    bool repeated = (at(TT::INT_LITERAL) or (mPos < mEnd and is_name(t.type)))
                    and tok(mPos + 1).type == TT::STAR;
    if (not repeated) {
      values.push_back(parse_data_constant());
      continue;
    }
    s::unique_ptr<ASTNode> count;
    if (at(TT::INT_LITERAL)) {
      count = parse_literal().node;
    } else {
      NameInfo info = resolve(t.value);
      if (not info.param)
        error(t, "repeat count " + quoted(t.value) + " must be a PARAMETER");
      count = make_var(t.value, info.type).node;
      ++mPos;
    }
    s::optional<long long> n = const_int(count.get(), t);
    if (not n) error(t, "repeat count must be an INTEGER constant");
    if (*n < 0) error(t, "repeat count must not be negative");
    ++mPos;
    s::unique_ptr<ASTNode> value = parse_data_constant();
    auto node = s::make_unique<Repeat>(count.get(), value.get());
    count.release();
    value.release();
    values.push_back(s::move(node));
  } while (accept(TT::COMMA));
  expect(TT::SLASH, "'/'");
  check_data_lists(variables, values, start);
  return s::make_unique<Data>(
      release_all(s::move(variables)), release_all(s::move(values)), label);
}

// After the name of a PARAMETER that is an array: the subscripts of an
// element, and maybe a part of it.
Expr Parser::parse_data_element(const Token& name, FunType type) {
  s::string what = "PARAMETER " + quoted(name.value) + " in a DATA value list";
  // gfortran: "Invalid initializer np in Data statement"
  if (not at(TT::LPAREN)) error(name, what + " needs subscripts");
  Expr value = parse_array_element(name.value, type, true);
  check_no_section(value.node.get(), name, what);
  if (at(TT::LPAREN)) value = parse_substring(s::move(value));
  if (const ASTNode* bad = not_constant(value.node.get(), name))
    error(name, what + ": " + non_constant_reason(bad));
  return value;
}

// [sign] constant, or [sign] PARAMETER name.
s::unique_ptr<ASTNode> Parser::parse_data_constant() {
  s::optional<UOP> sign;
  if (at(TT::PLUS)) sign = UOP::POS;
  else if (at(TT::MINUS)) sign = UOP::NEG;
  if (sign) ++mPos;
  // a sign before 1_'A' is an error at the constant
  skip_char_kind();
  const Token& t = peek();
  Expr value{nullptr, FunType(TY::UNKNOWN)};
  if (mPos < mEnd and is_name(t.type)) {
    // F77 9.1: only a literal constant may be signed
    if (sign)
      error(t, "sign before a PARAMETER name in a DATA value list");
    NameInfo info = resolve(t.value);
    if (not info.param)
      error(t, quoted(t.value) + " in a DATA value list must be a PARAMETER");
    ++mPos;
    value = info.is_array ? parse_data_element(t, info.type)
                          : make_var(t.value, info.type);
  } else {
    // gfortran: "Syntax error in DATA statement"
    if (sign and (at(TT::BOZ_LITERAL) or at(TT::CMPX_LITERAL)))
      error(t, s::string("sign before a ") +
            (at(TT::BOZ_LITERAL) ? "BOZ" : "COMPLEX") +
            " constant in a DATA value list");
    // gfortran accepts -2147483648 here, not in an expression
    value = parse_literal(sign == UOP::NEG);
    // 'ABC'(1:2), Fortran 90 (gfortran -std=legacy accepts it)
    if (t.type == TT::CHR_LITERAL and at(TT::LPAREN) and
        group_has_colon(mPos)) {
      value = parse_substring(s::move(value));
      auto* sub = static_cast<const Substring*>(value.node.get());
      for (const ASTNode* bound : {sub->first, sub->last})
        if (const ASTNode* bad = not_constant(bound, t))
          error(t, "substring in a DATA value list: " +
                non_constant_reason(bad));
    }
  }
  if (not sign) return s::move(value.node);
  FunType type = sign_type(value.type);
  if (type.type == TY::UNKNOWN)
    error(t, "sign before a non-numeric DATA value");
  return make_unary(*sign, s::move(value), type).node;
}

} // namespace f77i
