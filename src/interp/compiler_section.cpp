#include <compiler.h>

#include <array_layout.h>
#include <parser_util.h>

// Array sections (ADR-061). A section is an array of its own that SECTION
// and SECTION_AT describe before anything uses its elements; there is no
// operand for it. As gfortran does, the code computes the bounds and strides
// of all sections of an expression and of the target first, and then the
// other subscripts and the bounds of substrings.

namespace f77i {

namespace {

constexpr FunType WIDE(TY::INTEGER, 8);

} // namespace

// Whether node, no variable but a PARAMETER in it, may have a constant value.
bool Compiler::may_be_constant(const ASTNode* node) const {
  s::vector<const ASTNode*> open{node};
  while (not open.empty()) {
    const ASTNode* next = open.back();
    open.pop_back();
    if (auto* var = dynamic_cast<const Var*>(next)) {
      if (is_function_dummy(var->name)) return false;
      if (mEvaluation != nullptr and mEvaluation->env.loop(var->name))
        continue;
      auto sym = mUnit.symbols->find(var->name);
      if (not sym or not sym->get().is_param()) return false;
    } else if (auto* element = dynamic_cast<const Indexing*>(next)) {
      if (not element->constant) return false;
    } else if (auto* call = dynamic_cast<const Call*>(next)) {
      if (call->known != nullptr) continue;
      auto info = intrinsic(call->name);
      if (not info or not info->get().constant or
          mUnit.functions.contains(SymbolTable::key(call->name)))
        return false;
    } else if (dynamic_cast<const Lit*>(next) == nullptr and
               dynamic_cast<const UnaryOp*>(next) == nullptr and
               dynamic_cast<const BinaryOp*>(next) == nullptr) {
      return false;
    }
    for (const ASTNode* part : operands(next))
      if (part != nullptr) open.push_back(part);
  }
  return true;
}

// The value of node, which is numeric, as an INTEGER*8 if it is constant.
s::optional<s::int64_t> Compiler::constant_integer(const ASTNode* node) {
  // only what is constant is compiled here
  if (not may_be_constant(node)) {
    auto known = known_integers(node);
    return known and known->size() == 1 ? s::optional(known->front())
                                        : s::nullopt;
  }
  bool temps = mTemps;
  Operand value = compile_expr(node);
  if (value.kind == OK::CONSTANT) {
    mOperands.push_back(value);
    convert_top(WIDE);
    value = pop_operand();
  }
  drop(value);
  mTemps = temps;
  if (value.kind != OK::CONSTANT) return s::nullopt;
  return static_cast<s::int64_t>(value.value.integer);
}

// The array for the section node, with the extents that are constant.
s::uint32_t Compiler::describe_section(const ASTNode* node) {
  const Indexing& whole = indexing_of(node);
  const Var& variable = *whole.variable;
  const s::vector<ASTNode*>& indexes = whole.indexes->indexes;
  const ArrayDesc array = mChunk.arrays[subscripted_array(whole)];
  check_subscripts(whole);
  s::string name = "a section of " + array_text(array);
  ArrayDesc section{name, {}, 0, type_of(node), 0, 0, add_ref(name), 0, false,
                    false, false, false, true};
  check_type(section.type);
  for (s::size_t i = 0; i < indexes.size(); ++i) {
    auto* triplet = dynamic_cast<const Triplet*>(indexes[i]);
    if (triplet == nullptr) continue;
    const ArrayDim& dim = array.dims[i];
    bool last_dim = i + 1 == indexes.size();
    bool fixed = (array.adjustable >> i & 1) == 0;
    if (triplet->last == nullptr and array.open and last_dim)
      error("the last dimension of a section of the assumed-size array " +
            quoted(variable.name) + " needs an upper bound");
    for (const ASTNode* bound : {triplet->first, triplet->last, triplet->step})
      check_subscript(bound);
    auto value = [&](const ASTNode* bound, s::int64_t missing, bool known) {
      if (bound != nullptr) return constant_integer(bound);
      return known ? s::optional(missing) : s::nullopt;
    };
    auto first = value(triplet->first, dim.lower, fixed);
    auto last = value(triplet->last, dim.upper, fixed);
    auto step = value(triplet->step, 1, true);
    if (step == 0) error(zero_stride(array, i));
    if (first and last and step) {
      s::uint64_t count = subscript_count(*first, *last, *step);
      auto end = static_cast<s::int64_t>(
          static_cast<s::uint64_t>(*first) +
          (count - 1) * static_cast<s::uint64_t>(*step));
      for (s::int64_t subscript : {*first, end})
        if (count != 0 and fixed and
            (subscript < dim.lower or
             (subscript > dim.upper and not (array.assumed and last_dim))))
          error(outside_bounds(array, i, dim, subscript));
      if (count <= INT64_MAX) {
        section.dims.push_back(
            ArrayDim{1, static_cast<s::int64_t>(count), count, 0});
        continue;
      }
    }
    section.adjustable |= 1U << section.dims.size();
    section.dims.push_back(ArrayDim{1, 0, 0, 0});
  }
  return add_array(s::move(section));
}

// A subscript, or a bound or stride of one of a section, if it is given.
void Compiler::check_subscript(const ASTNode* node) {
  if (node == nullptr) return;
  require(node, {TY::INTEGER, TY::REAL, TY::DOUBLE}, "a subscript");
  if (element_array(node) != NO_ARRAY) unsupported("an array as a subscript");
}

// The subscripts of an element or section, if there is an array constructor or
// a PARAMETER array in them: none may be an array, whoever asks.
void Compiler::check_subscripts(const Indexing& node) {
  if (not node.constructs) return;
  for (const ASTNode* index : node.indexes->indexes)
    if (not is_triplet(index) and first_array(index) != NO_ARRAY)
      unsupported("an array as a subscript");
}

// The code that computes the bounds and strides of the section node, and the
// one for the rest of it.
void Compiler::push_section(const ASTNode* node) {
  push_task(EK::SECTION, node);
  const s::vector<ASTNode*>& indexes = indexing_of(node).indexes->indexes;
  for (s::size_t i = indexes.size(); i-- > 0;)
    if (auto* triplet = dynamic_cast<const Triplet*>(indexes[i]))
      for (const ASTNode* bound :
           {triplet->step, triplet->last, triplet->first})
        if (bound != nullptr) push_visit_as(bound, WIDE);
}

void Compiler::push_section_place(const ASTNode* node) {
  const s::vector<ASTNode*>& indexes = indexing_of(node).indexes->indexes;
  auto* sub = dynamic_cast<const Substring*>(node);
  if (sub == nullptr and s::ranges::all_of(indexes, is_triplet)) return;
  push_task(EK::SECTION_AT, node);
  if (sub != nullptr) push_bounds(*sub);
  for (s::size_t i = indexes.size(); i-- > 0;) {
    if (is_triplet(indexes[i])) continue;
    check_subscript(indexes[i]);
    push_visit_as(indexes[i], WIDE);
  }
}

void Compiler::finish_section(const ASTNode* node) {
  const Indexing& whole = indexing_of(node);
  const s::vector<ASTNode*>& indexes = whole.indexes->indexes;
  s::uint32_t along = 0;
  // the dimensions with a first and a last subscript, and a step
  s::uint32_t given[3] = {};
  int pops = 0;
  for (s::size_t i = 0; i < indexes.size(); ++i) {
    auto* triplet = dynamic_cast<const Triplet*>(indexes[i]);
    if (triplet == nullptr) continue;
    along |= 1U << i;
    const ASTNode* bounds[] = {triplet->first, triplet->last, triplet->step};
    for (s::size_t k = 0; k < 3; ++k) {
      if (bounds[k] == nullptr) continue;
      given[k] |= 1U << i;
      pop_operand();
      ++pops;
    }
  }
  need_bounds(mChunk.arrays[subscripted_array(whole)]);
  emit(Op::SECTION, {product_array(node), subscripted_array(whole), along,
                     given[0], given[1], given[2]}, pops);
}

void Compiler::finish_section_place(const ASTNode* node) {
  const Indexing& whole = indexing_of(node);
  s::uint32_t along = 0;
  int pops = 0;
  s::uint32_t given = 0;
  if (auto* sub = dynamic_cast<const Substring*>(node)) {
    given = pop_bounds(*sub);
    pops = s::popcount(given);
  }
  const s::vector<ASTNode*>& indexes = whole.indexes->indexes;
  for (s::size_t i = 0; i < indexes.size(); ++i) {
    if (is_triplet(indexes[i])) {
      along |= 1U << i;
    } else {
      pop_operand();
      ++pops;
    }
  }
  emit(Op::SECTION_AT,
       {product_array(node), subscripted_array(whole), along, given,
        add_name(SymbolTable::key(whole.variable->name))}, pops);
}

// Whether the elements of the section node lie one after the other whatever
// the values in it are, by gfortran's rules.
bool Compiler::simply_contiguous(const ASTNode* node) {
  if (dynamic_cast<const Substring*>(node) != nullptr) return false;
  const Indexing& whole = indexing_of(node);
  const ArrayDesc array = mChunk.arrays[subscripted_array(whole)];
  const s::vector<ASTNode*>& indexes = whole.indexes->indexes;
  bool full = true;           // the dimensions so far are whole
  for (s::size_t i = 0; i < indexes.size(); ++i) {
    auto* triplet = dynamic_cast<const Triplet*>(indexes[i]);
    if (triplet == nullptr) {
      full = false;
      continue;
    }
    if (triplet->step != nullptr and constant_integer(triplet->step) != 1)
      return false;
    s::optional<s::int64_t> first;
    s::optional<s::int64_t> last;
    if (triplet->first != nullptr) first = constant_integer(triplet->first);
    if (triplet->last != nullptr) last = constant_integer(triplet->last);
    if (not full and (not first or first != last)) return false;
    bool fixed = (array.adjustable >> i & 1) == 0;
    const ArrayDim& dim = array.dims[i];
    full = full and
           (triplet->first == nullptr or (fixed and first == dim.lower)) and
           (triplet->last == nullptr or (fixed and last == dim.upper));
  }
  return true;
}

} // namespace f77i
