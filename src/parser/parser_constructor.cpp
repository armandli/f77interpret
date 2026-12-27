#include <parser.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include <parser_util.h>
#include <typing.h>

// Array constructors (ADR-063): (/ ... /) and [ ... ] of Fortran 90 and 2003.

namespace f77i {

// (/ [type ::] item {, item} /), or the same in brackets, at the first token.
// The items may be missing only after a type.
Expr Parser::parse_constructor() {
  const Token& open = peek();
  bool slashes = not accept(TT::LBRACKET);
  ++mArrays;
  ++mConstantArrays;
  if (slashes) mPos += 2;
  auto node = s::make_unique<ArrayConstructor>();
  int outer_depth = s::exchange(mItemDepth, 0);
  ++mOpenConstructors;
  if (slashes) ++mSlashLists;
  if (constructor_type_ahead()) {
    parse_constructor_type(*node);
  } else if (is_name(peek().type) and tok(mPos + 1).type == TT::COLON and
             tok(mPos + 2).type == TT::COLON) {
    // gfortran takes no DOUBLE COMPLEX, either
    error(peek(), quoted(peek().value) + " cannot be the type of an array "
          "constructor");
  }
  if (not at_constructor_end(slashes)) {
    do {
      append(node->items, parse_constructor_item());
    } while (accept(TT::COMMA));
  } else if (not node->typed) {
    empty_constructor(open);
  }
  if (slashes) {
    expect(TT::SLASH, "'/)'");
    expect(TT::RPAREN, "'/)'");
    --mSlashLists;
  } else {
    expect(TT::RBRACKET, "']'");
  }
  if (--mOpenConstructors == 0) mLoopVars.clear();
  if (node->typed) check_constructor_items(*node, open);
  else node->rtype = node_type(first_item(*node));
  int depth = s::exchange(mItemDepth, outer_depth) + 1;
  FunType type = node->rtype;
  return Expr{s::move(node), type, depth};
}

// gfortran: "Empty array constructor at (1) is not allowed"
void Parser::empty_constructor(const Token& open) const {
  error(open, "an array constructor without items needs a type, as in "
        "[INTEGER ::]");
}

bool Parser::at_constructor_end(bool slashes) const {
  return slashes ? at_slash_end() : at(TT::RBRACKET);
}

// A type keyword, maybe with a length or kind, and '::'; [REAL(2), X] and
// [REAL, X] have none.
bool Parser::constructor_type_ahead() const {
  s::size_t i = type_keyword_end(mPos);
  if (i == mPos) return false;
  if (tok(i).type == TT::STAR) {
    ++i;
    if (tok(i).type != TT::LPAREN) ++i;
  }
  if (tok(i).type == TT::LPAREN) i = matching_paren(i) + 1;
  return i + 1 < mEnd and tok(i).type == TT::COLON and
         tok(i + 1).type == TT::COLON;
}

// The type of the items: INTEGER, REAL(8), REAL(KIND=8), CHARACTER(3),
// CHARACTER*3, ... '::'. gfortran takes no INTEGER*8 here ("Invalid
// type-spec").
void Parser::parse_constructor_type(ArrayConstructor& node) {
  const Token& t = peek();
  mPos = type_keyword_end(mPos);
  node.typed = true;
  node.rtype = FunType(t.type == TT::INTEGER ? TY::INTEGER
                       : t.type == TT::REAL ? TY::REAL
                       : t.type == TT::DBLPREC ? TY::DOUBLE
                       : t.type == TT::COMPLEX ? TY::COMPLEX
                       : t.type == TT::LOGICAL ? TY::LOGICAL
                                               : TY::CHARACTER);
  if (node.rtype.type == TY::CHARACTER) {
    parse_constructor_length(node);
  } else if (at(TT::STAR)) {
    error(peek(), "a length is not allowed in the type of an array "
          "constructor; use " + s::string(type_keyword(node.rtype.type)) +
          "(kind)");
  } else if (at(TT::LPAREN)) {
    if (t.type == TT::DBLPREC)
      error(peek(), "a kind is not allowed for DOUBLE PRECISION");
    ++mPos;
    if (keyword_ahead("KIND")) mPos += 2;
    s::size_t kind = parse_constructor_kind();
    s::size_t size = node.rtype.type == TY::COMPLEX ? 2 * kind : kind;
    s::optional<FunType> sized = sized_type(node.rtype.type, size);
    if (not sized)
      error(t, "invalid kind " + s::to_string(kind) + " for " +
            type_keyword(node.rtype.type));
    node.rtype = *sized;
    close_paren();
  }
  // constructor_type_ahead has seen the '::'
  expect(TT::COLON, "'::'");
  expect(TT::COLON, "'::'");
}

// A constant INTEGER expression; 0 for a negative one, which is no kind.
s::size_t Parser::parse_constructor_kind() {
  const Token& start = peek();
  Expr kind = parse_expr();
  s::optional<long long> value;
  if (kind.type.type == TY::INTEGER and
      not_constant(kind.node.get(), start) == nullptr)
    value = const_int(kind.node.get(), start);
  if (not value)
    error(start, "the kind of an array constructor must be a constant INTEGER "
          "expression");
  return static_cast<s::size_t>(s::clamp(*value, 0LL, 255LL));
}

// name= at mPos
bool Parser::keyword_ahead(s::string_view name) const {
  return mPos < mEnd and is_name(peek().type) and
         same_name(peek().value, name) and tok(mPos + 1).type == TT::EQUALS;
}

// After CHARACTER: *n, *(n), or ( [LEN=]n [, [KIND=]kind] ) in any order with
// keywords. A length that is not constant stays in the node.
void Parser::parse_constructor_length(ArrayConstructor& node) {
  bool star = accept(TT::STAR);
  if (star and not at(TT::LPAREN)) {
    node.rtype = parse_length(TY::CHARACTER, false);
    return;
  }
  if (not accept(TT::LPAREN)) return;
  bool length = false;
  bool kind = false;
  do {
    const Token& start = peek();
    if (not star and (keyword_ahead("KIND") or
                      (length and not keyword_ahead("LEN")))) {
      if (kind) unexpected(start);
      kind = true;
      if (keyword_ahead("KIND")) mPos += 2;
      s::size_t value = parse_constructor_kind();
      // gfortran's kind 4 has characters of 4 bytes
      if (value != 1)
        error(start, "unsupported kind " + s::to_string(value) +
              " for CHARACTER");
      continue;
    }
    if (length) unexpected(start);
    length = true;
    if (not star and keyword_ahead("LEN")) mPos += 2;
    // gfortran: "Type-spec at (1) cannot contain an asterisk for a type
    // parameter"
    if (at(TT::STAR) or at(TT::COLON))
      error(peek(), "the CHARACTER length of an array constructor must be an "
            "expression, not '" + s::string(peek().value) + "'");
    Expr value = parse_expr();
    if (value.type.type != TY::INTEGER and value.type.type != TY::UNKNOWN)
      error(start, "CHARACTER length must be INTEGER, not " +
            type_text(value.type));
    s::optional<long long> n;
    if (not_constant(value.node.get(), start) == nullptr)
      n = const_int(value.node.get(), start);
    if (n) {
      node.rtype = FunType(TY::CHARACTER,
                           static_cast<s::size_t>(s::max(*n, 0LL)));
    } else {
      node.rtype = FunType(TY::CHARACTER, VT::VARLEN);
      mItemDepth = s::max(mItemDepth, value.depth);
      node.length = value.node.release();
    }
  } while (not star and accept(TT::COMMA));
  close_paren();
}

// An expression or an implied DO, by the same rule as in an I/O list (ADR-031).
s::unique_ptr<ASTNode> Parser::parse_constructor_item() {
  const Token& start = peek();
  if (at(TT::LPAREN) and has_equals(mPos)) {
    int depth = s::exchange(mItemDepth, 0);
    auto loop = parse_implied_do(&Parser::parse_constructor_item, LL::ARRAY);
    mItemDepth = s::max(depth, mItemDepth + 1);
    return loop;
  }
  s::size_t loops = mLoopVars.size();
  if (at(TT::BOZ_LITERAL))
    error(start, "BOZ constant " + s::string(start.value) +
          " is not allowed in an array constructor");
  Expr item = parse_expr();
  // gfortran has an internal error there
  if (is_hollerith(item.node.get()))
    error(start, "a Hollerith constant is not allowed in an array "
          "constructor");
  if (auto* var = dynamic_cast<const Var*>(item.node.get());
      var != nullptr and assumed_size(var->name))
    error(start, "assumed-size array " + quoted(var->name) + " cannot be an "
          "item of an array constructor without subscripts");
  // the loops of [(...)] are within those around it, not those in an argument
  if (not item.node->is_constructor()) mLoopVars.resize(loops);
  mItemDepth = s::max(mItemDepth, item.depth);
  return s::move(item.node);
}

// The variable var of an implied DO with the loops whose variables are in
// mLoopVars from first on (gfortran: "DO-iterator 'i' at (1) is inside
// iterator of the same name").
void Parser::check_loop_var(const Token& var, s::size_t first) {
  for (s::size_t i = first; i < mLoopVars.size(); ++i)
    if (same_name(mLoopVars[i], var.value))
      error(var, "implied DO variable " + quoted(var.value) +
            " is the variable of an implied DO within it, too");
  mLoopVars.push_back(var.value);
}

// The constant items must fit the type, as in an assignment.
void Parser::check_constructor_items(
    const ArrayConstructor& node,
    const Token& at) const
{
  s::vector<const ASTNode*> open(node.items.begin(), node.items.end());
  while (not open.empty()) {
    const ASTNode* item = open.back();
    open.pop_back();
    if (auto* loop = dynamic_cast<const ImpliedDo*>(item)) {
      open.insert(open.end(), loop->items.begin(), loop->items.end());
    } else if (item->is_constructor()) {
      auto& inner = static_cast<const ArrayConstructor&>(*item);
      // the others have been converted to its own
      if (not inner.typed)
        open.insert(open.end(), inner.items.begin(), inner.items.end());
    } else {
      check_const_range(item, node.rtype, at, "array constructor");
    }
  }
}

} // namespace f77i
