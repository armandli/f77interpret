#include <compiler.h>

#include <algorithm>

#include <parser_util.h>
#include <typing.h>

// The parser accepts an operand whose type it leaves UNKNOWN (TRANSFER, or
// REAL*8 AMAX1, ADR-024) everywhere. Its type is known here, and these are
// the parser's rules for it; code for a value of another type than its
// context takes would unbalance the value stack.

namespace f77i {

namespace {

bool is_int_or_real(TY type) {
  return type == TY::INTEGER or type == TY::REAL or type == TY::DOUBLE;
}

} // namespace

// The type of node, or the declared one of a name in it (REAL*8 AMAX1):
// gfortran gives the first reference in a unit that type. Values that fit
// either way are accepted and converted.
FunType Compiler::declared_type(const ASTNode* node) {
  FunType type = type_of(node);
  if (not is_int_or_real(type.type)) return type;
  s::vector<const ASTNode*> nodes{node};
  while (not nodes.empty()) {
    const ASTNode* next = nodes.back();
    nodes.pop_back();
    if (next == nullptr or node_type(next).type != TY::UNKNOWN) continue;
    if (auto* call = dynamic_cast<const Call*>(next)) {
      auto sym = mUnit.symbols->find(call->name);
      if (sym and sym->get().typed and is_int_or_real(sym->get().type.type))
        return sym->get().type;
    }
    s::vector<const ASTNode*> parts = operands(next);
    nodes.insert(nodes.end(), parts.begin(), parts.end());
  }
  return type;
}

// node, called what in the message, has one of types; REAL*8 is REAL there.
void Compiler::require(
    const ASTNode* node,
    s::initializer_list<TY> types,
    s::string_view what)
{
  if (node == nullptr or is_hollerith(node) or is_boz(node)) return;
  FunType type = type_of(node);
  auto fits = [&](FunType t) {
    return s::ranges::find(types, t.type) != types.end();
  };
  if (fits(type) or fits(declared_type(node))) return;
  s::string wanted;
  for (TY t : types)
    if (t != TY::DOUBLE)
      wanted += (wanted.empty() ? "" : " or ") + s::string(type_keyword(t));
  error(s::string(what) + " must be " + wanted + ", not " + type_text(type));
}

void Compiler::check_operands(BOP op, FunType left, FunType right) const {
  bool fit = false;
  bool numeric = is_numeric(left.type) and is_numeric(right.type);
  if (op == BOP::CAT) {
    fit = left.type == TY::CHARACTER and right.type == TY::CHARACTER;
  } else if (is_relational(op)) {
    bool ordering = op != BOP::EQ and op != BOP::NE;
    bool complex = left.type == TY::COMPLEX or right.type == TY::COMPLEX;
    fit = (numeric and not (ordering and complex)) or
          (left.type == TY::CHARACTER and right.type == TY::CHARACTER);
  } else if (op == BOP::AND or op == BOP::OR or op == BOP::EQV or
             op == BOP::NEQV) {
    fit = left.type == TY::LOGICAL and right.type == TY::LOGICAL;
  } else {
    fit = numeric;
  }
  if (not fit)
    error("operands of operator " + quoted(operator_name(op)) + " are " +
          type_text(left) + "/" + type_text(right));
}

void Compiler::check_operand(const UnaryOp& node) {
  if (node.op == UOP::PAREN) return;
  FunType type = type_of(node.expr);
  if (node.op == UOP::NOT ? type.type == TY::LOGICAL : is_numeric(type.type))
    return;
  error("operand of unary operator " +
        quoted(node.op == UOP::NOT ? ".NOT." : node.op == UOP::NEG ? "-"
                                                                   : "+") +
        " is " + type_text(type));
}

// What is wrong with arguments of these types, UNKNOWN for constants without
// a type; empty when nothing is.
s::string Compiler::argument_error(
    s::string_view name,
    const IntrinsicInfo& info,
    s::span<const FunType> types)
{
  s::size_t count = types.size();
  s::size_t checked = s::min<s::size_t>(count, info.checked);
  s::string intrinsic(name);
  for (s::size_t i = 0; i < checked; ++i)
    if (types[i].type != TY::UNKNOWN and
        not intrinsic_accepts(info, types[i], i, count))
      return (checked == 1 ? "argument" : "argument " + s::to_string(i + 1)) +
             " of " + intrinsic + " must be " +
             intrinsic_domain_text(info, i, count) + ", not " +
             type_text(types[i]);
  if (not same_type_args(info, types))
    return "arguments of " + intrinsic + " must have the same type";
  for (s::size_t i = 1; i < s::min<s::size_t>(checked, info.same_kind); ++i)
    if (types[0].type != TY::UNKNOWN and types[i].type != TY::UNKNOWN and
        (types[0].type != types[i].type or
         (types[0].size != types[i].size and
          types[0].type != TY::CHARACTER)))
      return "arguments of " + intrinsic + " must have the same type and kind";
  if ((same_name(name, "CMPLX") or same_name(name, "DCMPLX")) and
      count > 1 and types[0].type == TY::COMPLEX)
    return "a second argument of " + intrinsic +
           " is not allowed when the first is COMPLEX";
  return {};
}

// Parser::check_intrinsic_args for arguments of UNKNOWN type.
void Compiler::check_arguments(const Call& node, const IntrinsicInfo& info) {
  const s::vector<ASTNode*>& args = node.arguments;
  // the parser does not look at it
  if (same_name(node.name, "INDEX") and args.size() > 2)
    require(args[2], {TY::LOGICAL}, "argument 3 of INDEX");
  auto is_unknown = [](const ASTNode* arg) {
    return arg != nullptr and node_type(arg).type == TY::UNKNOWN;
  };
  if (s::ranges::none_of(args, is_unknown)) return;
  s::size_t count = args.size();
  if (info.kind_index != 0) count = s::min<s::size_t>(count, info.kind_index);
  s::vector<FunType> types(count, FunType(TY::UNKNOWN));
  auto is_typed = [&](s::size_t i) {
    return args[i] != nullptr and not is_boz(args[i]) and
           not is_hollerith(args[i]);
  };
  for (s::size_t i = 0; i < count; ++i)
    if (is_typed(i)) types[i] = type_of(args[i]);
  s::string message = argument_error(node.name, info, types);
  if (message.empty()) return;
  for (s::size_t i = 0; i < count; ++i)
    if (is_typed(i)) types[i] = declared_type(args[i]);
  if (not argument_error(node.name, info, types).empty()) error(message);
}

// Argument i of the statement function reference node has the type of its
// dummy.
void Compiler::check_dummy(const Call& node, s::size_t i, FunType dummy) {
  const ASTNode* argument = node.arguments[i];
  if (node_type(argument).type != TY::UNKNOWN) return;
  FunType type = type_of(argument);
  if (same_type(type, dummy) or same_type(declared_type(argument), dummy) or
      (type.type == dummy.type and type.type == TY::CHARACTER))
    return;
  error("type mismatch in argument " + s::to_string(i + 1) +
        " of statement function " + quoted(node.name) + ": passed " +
        type_text(type) + " to " + type_text(dummy));
}

} // namespace f77i
