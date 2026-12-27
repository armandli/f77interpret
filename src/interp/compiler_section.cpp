#include <compiler.h>

#include <array_layout.h>
#include <parser_util.h>

// Array sections (ADR-061). A section is an array of its own that SECTION
// and SECTION_AT describe before anything uses its elements; there is no
// operand for it. As gfortran does, the code computes the bounds and strides
// of all sections of an expression and of the target first, and then the
// other subscripts and the bounds of substrings. If some of these subscripts
// are arrays, vector subscripts (ADR-065), SECTION_LIST takes the place of
// SECTION_AT, and GATHER copies the elements before anything reads them.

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
  s::uint32_t vectors = vectors_of(whole).dims;
  number_arrays(whole);
  s::string name = "a section of " + array_text(array);
  ArrayDesc section{name, {}, 0, type_of(node), 0, 0, add_ref(name), 0, false,
                    false, false, false, true};
  check_type(section.type);
  for (s::size_t i = 0; i < indexes.size(); ++i) {
    if ((vectors >> i & 1) != 0) {
      check_vector(indexes[i]);
      s::uint64_t count = extents({indexes[i]}).front();
      bool known = count <= INT64_MAX;
      if (not known) section.adjustable |= 1U << section.dims.size();
      section.dims.push_back(
          known ? ArrayDim{1, static_cast<s::int64_t>(count), count, 0}
                : ArrayDim{1, 0, 0, 0});
      continue;
    }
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

// A subscript that is no array, or a bound or stride of one of a section, if
// it is given.
void Compiler::check_subscript(const ASTNode* node) {
  if (node == nullptr) return;
  require(node, {TY::INTEGER, TY::REAL, TY::DOUBLE}, "a subscript");
  if (element_array(node) != NO_ARRAY)
    error("the bounds and the stride of an array section must be scalars");
}

// ------------------------------------------------------------------
// vector subscripts
// ------------------------------------------------------------------

// Which subscripts of node are arrays, found once: they may have others in
// them.
Compiler::Vectors& Compiler::vectors_of(const Indexing& node) {
  if (auto it = mVectors.find(&node); it != mVectors.end()) return it->second;
  Vectors vectors;
  const s::vector<ASTNode*>& indexes = node.indexes->indexes;
  // more subscripts than an array may have are an error elsewhere
  for (s::size_t i = 0; i < s::min(indexes.size(), MAX_RANK); ++i)
    if (node.arrays and not is_triplet(indexes[i]) and
        tree_rank(indexes[i]) != 0)
      vectors.dims |= 1U << i;
  return mVectors.emplace(&node, s::move(vectors)).first->second;
}

// The number of dimensions of the value of node, as rank_of finds it. That
// gives the arrays it finds their storage, but whoever only asks what kind of
// reference there is must not change the order in which they get it.
s::size_t Compiler::tree_rank(const ASTNode* node) {
  return find_array(node).rank;
}

// The first operand of node that is an array, with its rank; node nullptr and
// 0 without one.
Compiler::Found Compiler::find_array(const ASTNode* node) {
  s::vector<const ASTNode*> open{node};
  while (not open.empty()) {
    const ASTNode* next = open.back();
    open.pop_back();
    if (next == nullptr) continue;
    if (is_array(next)) {
      s::string_view name = static_cast<const Var&>(*next).name;
      if (is_function_dummy(name)) continue;
      return Found{next, mUnit.symbols->find(name)->get().dims->size()};
    }
    if (next->is_constructor()) return Found{next, 1};
    if (is_section(next)) {
      const Indexing& whole = indexing_of(next);
      auto triplets = s::ranges::count_if(whole.indexes->indexes, is_triplet);
      return Found{next, static_cast<s::size_t>(
          triplets + s::popcount(vectors_of(whole).dims))};
    }
    if (auto f = array_function(next)) {
      auto it = mRanks.find(next);
      if (it == mRanks.end())
        it = mRanks.emplace(
            next, function_rank(static_cast<const Call&>(*next), *f)).first;
      if (it->second != 0) return Found{next, it->second};
      continue;
    }
    s::vector<const ASTNode*> below = element_operands(next);
    open.insert(open.end(), below.rbegin(), below.rend());
  }
  return Found{nullptr, 0};
}

// The same for a reference to f, a function whose value may be an array; its
// arguments are not checked yet.
s::size_t Compiler::function_rank(const Call& node, IF f) {
  auto rank = [&](s::size_t i) {
    return i < node.arguments.size() ? tree_rank(node.arguments[i]) : 0;
  };
  auto given = [&](s::size_t i) {
    return i < node.arguments.size() and node.arguments[i] != nullptr;
  };
  if (is_reduction(f)) {
    const ASTNode* dim = array_argument(node, "DIM");
    if (dim == nullptr) return is_location(f) and rank(0) != 0 ? 1 : 0;
    return s::max<s::size_t>(rank(0), 1) - 1;
  }
  switch (f) {
  case IF::LBOUND: case IF::UBOUND:
    return given(1) or rank(0) == 0 ? 0 : 1;

  case IF::TRANSFER:
    return given(2) or rank(1) != 0 ? 1 : 0;

  case IF::PACK: case IF::SHAPE:
    return 1;

  case IF::TRANSPOSE:
    return 2;

  case IF::MATMUL:
    return rank(0) + rank(1) == 3 ? 1 : 2;

  case IF::SPREAD:
    return rank(0) + 1;

  case IF::UNPACK:
    return rank(1);

  case IF::CSHIFT: case IF::EOSHIFT:
    return rank(0);

  // RESHAPE: as many as its SHAPE has elements
  default:
    if (auto count = given(1) ? tree_count(node.arguments[1]) : s::nullopt)
      return static_cast<s::size_t>(*count);
    return rank_of(&node);
  }
}

// The number of elements of node, an array with one dimension, found like its
// rank; nullopt where that is not easy: MATMUL, reductions with DIM, TRANSFER
// without SIZE, and bounds with functions.
s::optional<s::uint64_t> Compiler::tree_count(const ASTNode* node) {
  while (true) {
    node = find_array(node).node;
    if (node == nullptr) return s::nullopt;
    auto f = array_function(node);
    if (not f) break;
    auto& call = static_cast<const Call&>(*node);
    auto given = [&](s::size_t i) -> const ASTNode* {
      return i < call.arguments.size() ? call.arguments[i] : nullptr;
    };
    if (is_location(*f) and array_argument(call, "DIM") == nullptr)
      return tree_rank(given(0));
    switch (*f) {
    // of one dimension, so without DIM
    case IF::SHAPE: case IF::LBOUND: case IF::UBOUND:
      return tree_rank(given(0));

    case IF::CSHIFT: case IF::EOSHIFT:
      node = given(0);

    break; case IF::UNPACK:
      node = given(1);

    break; case IF::PACK:
      node = given(2);

    break; case IF::SPREAD: case IF::TRANSFER:
      if (auto copies = plain_integer(given(2)))
        return static_cast<s::uint64_t>(s::max<s::int64_t>(*copies, 0));
      return s::nullopt;

    break; default:
      return s::nullopt;
    }
  }
  if (node->is_constructor()) {
    s::uint64_t all = 0;
    for (const ASTNode* item : constructor_of(node).items) {
      s::optional<s::uint64_t> elements = 1;
      if (auto* loop = dynamic_cast<const ImpliedDo*>(item)) {
        for (const ASTNode* part : loop->items)
          if (dynamic_cast<const ImpliedDo*>(part) != nullptr or
              tree_rank(part) != 0)
            return s::nullopt;
        elements = count_trips(loop->first, loop->last, loop->step);
        if (elements) *elements *= loop->items.size();
      } else if (tree_rank(item) != 0) {
        elements = tree_count(item);
      }
      if (not elements) return s::nullopt;
      all += *elements;
    }
    return all;
  }
  const Var* variable = is_array(node) ? static_cast<const Var*>(node)
                                       : indexing_of(node).variable;
  auto sym = mUnit.symbols->find(variable->name);
  if (not sym or sym->get().dims == nullptr) return s::nullopt;
  const s::vector<ASTNode*>& dims = *sym->get().dims;
  auto whole = [&](s::size_t i) {
    auto* bound = static_cast<const Bound*>(dims[i]);
    return count_trips(bound->lower, bound->upper, nullptr);
  };
  if (is_array(node)) return dims.size() == 1 ? whole(0) : s::nullopt;
  const Indexing& section = indexing_of(node);
  const s::vector<ASTNode*>& indexes = section.indexes->indexes;
  s::uint32_t vectors = vectors_of(section).dims;
  if (indexes.size() != dims.size()) return s::nullopt;
  for (s::size_t i = 0; i < indexes.size(); ++i) {
    if ((vectors >> i & 1) != 0) return tree_count(indexes[i]);
    auto* triplet = dynamic_cast<const Triplet*>(indexes[i]);
    if (triplet == nullptr) continue;
    auto* bound = static_cast<const Bound*>(dims[i]);
    if (triplet->first == nullptr and triplet->last == nullptr and
        triplet->step == nullptr)
      return whole(i);
    return count_trips(
        triplet->first != nullptr ? triplet->first : bound->lower,
        triplet->last != nullptr ? triplet->last : bound->upper,
        triplet->step);
  }
  return s::nullopt;
}

// The number of values from first, 1 if it is not given, to last.
s::optional<s::uint64_t> Compiler::count_trips(
    const ASTNode* first,
    const ASTNode* last,
    const ASTNode* step)
{
  auto from = first == nullptr ? 1 : plain_integer(first);
  auto to = plain_integer(last);
  auto by = step == nullptr ? 1 : plain_integer(step);
  if (not from or not to or not by or *by == 0) return s::nullopt;
  return subscript_count(*from, *to, *by);
}

// The value of node, a constant without functions.
s::optional<s::int64_t> Compiler::plain_integer(const ASTNode* node) {
  if (node == nullptr) return s::nullopt;
  s::vector<const ASTNode*> open{node};
  while (not open.empty()) {
    const ASTNode* next = open.back();
    open.pop_back();
    if (is_array(next) or dynamic_cast<const Call*>(next) != nullptr or
        dynamic_cast<const Star*>(next) != nullptr or
        next->is_constructor() or is_section(next))
      return s::nullopt;
    if (auto* element = dynamic_cast<const Indexing*>(next)) {
      if (not element->constant) return s::nullopt;
      const s::vector<ASTNode*>& indexes = element->indexes->indexes;
      open.insert(open.end(), indexes.begin(), indexes.end());
      continue;
    }
    s::vector<const ASTNode*> below = operands(next);
    open.insert(open.end(), below.begin(), below.end());
  }
  return constant_integer(node);
}

// Describes the arrays in the scalar subscripts of node, which without vector
// subscripts were looked for here to refuse them. It decides their numbers,
// and so the operands in the code of all programs.
void Compiler::number_arrays(const Indexing& node) {
  if (not node.constructs) return;
  const s::vector<ASTNode*>& indexes = node.indexes->indexes;
  s::uint32_t vectors = vectors_of(node).dims;
  for (s::size_t i = 0; i < indexes.size(); ++i)
    if (not is_triplet(indexes[i]) and
        (i >= MAX_RANK or (vectors >> i & 1) == 0))
      first_array(indexes[i]);
}

// gfortran: "Array index at (1) is an array of rank 2"
void Compiler::check_vector(const ASTNode* index) {
  require(index, {TY::INTEGER, TY::REAL, TY::DOUBLE}, "a subscript");
  s::size_t rank = rank_of(index);
  if (rank != 1)
    error("a subscript must be a scalar or an array with one dimension, not " +
          s::to_string(rank));
}

// The elements of node, a section, get values. gfortran: "Elements with the
// same value at (1) and (2) in vector subscript in a variable definition
// context". It does not look at a PARAMETER array or a section of one alone,
// nor do those that are not constant count: there the last value stays.
void Compiler::check_vector_target(const ASTNode* node) {
  if (not has_vectors(node)) return;
  const Indexing& whole = indexing_of(node);
  s::uint32_t vectors = vectors_of(whole).dims;
  for (const ASTNode* index : whole.indexes->indexes) {
    bool vector = (vectors & 1) != 0;
    vectors >>= 1;
    if (not vector or names_array(index)) continue;
    uset<s::int64_t> values;
    auto add = [&](s::int64_t value) {
      if (not values.insert(value).second)
        error("the vector subscript of " + quoted(whole.variable->name) +
              " has the value " + s::to_string(value) +
              " twice, but its elements are changed");
    };
    if (auto all = constant_vector(index)) {
      for (s::int64_t value : *all)
        add(value);
    } else if (index->is_constructor()) {
      // as far as the items are constant
      for (const ASTNode* item : constructor_of(index).items) {
        if (dynamic_cast<const ImpliedDo*>(item) != nullptr) continue;
        if (first_array(item) == NO_ARRAY) {
          if (auto value = constant_integer(item)) add(*value);
        } else if (auto part = constant_vector(item)) {
          for (s::int64_t value : *part)
            add(value);
        }
      }
    }
  }
}

// Whether the implied DOs in node, with those within others, have no more than
// a million trips.
bool Compiler::has_few_trips(const ASTNode* node) {
  constexpr s::uint64_t UNKNOWN_TRIPS = 1000;
  constexpr s::uint64_t MOST = 1000000;
  struct Part {
    const ASTNode* node;
    s::uint64_t trips;        // of the loops around it
  };
  s::uint64_t all = 0;
  s::vector<Part> open{Part{node, 1}};
  while (not open.empty()) {
    auto [next, trips] = open.back();
    open.pop_back();
    if (auto* loop = dynamic_cast<const ImpliedDo*>(next)) {
      s::uint64_t own = count_trips(loop->first, loop->last, loop->step)
                            .value_or(UNKNOWN_TRIPS);
      if (own > MOST) return false;
      trips *= own;
      all += trips;
      if (all > MOST) return false;
      for (const ASTNode* item : loop->items)
        open.push_back(Part{item, trips});
      continue;
    }
    // operands gives the items of loops as if they were none
    if (next->is_constructor())
      for (const ASTNode* item : constructor_of(next).items)
        open.push_back(Part{item, trips});
    else
      for (const ASTNode* below : operands(next))
        if (below != nullptr) open.push_back(Part{below, trips});
  }
  return true;
}

// The values of index, a vector subscript, nullopt if it is not constant or
// takes too long to compute. What is wrong in it is an error of its code.
s::optional<s::vector<s::int64_t>> Compiler::constant_vector(
    const ASTNode* index)
{
  if (not has_few_trips(index)) return s::nullopt;
  try {
    if (auto array = constant_array(*index, data_env(), WIDE))
      return integers_in(*array);
  } catch (const compile_error&) {
  }
  return s::nullopt;
}

// ------------------------------------------------------------------
// code
// ------------------------------------------------------------------

// The code that computes the bounds and strides of the section node, and the
// one for the rest of it.
void Compiler::push_section(const ASTNode* node) {
  if (not f77i::is_section(node)) return;     // vector subscripts only
  push_task(EK::SECTION, node);
  const s::vector<ASTNode*>& indexes = indexing_of(node).indexes->indexes;
  for (s::size_t i = indexes.size(); i-- > 0;)
    if (auto* triplet = dynamic_cast<const Triplet*>(indexes[i]))
      for (const ASTNode* bound :
           {triplet->step, triplet->last, triplet->first})
        if (bound != nullptr) push_visit_as(bound, WIDE);
}

void Compiler::push_section_place(const ASTNode* node) {
  const Indexing& whole = indexing_of(node);
  const s::vector<ASTNode*>& indexes = whole.indexes->indexes;
  auto* sub = dynamic_cast<const Substring*>(node);
  if (sub == nullptr and s::ranges::all_of(indexes, is_triplet)) return;
  Vectors& vectors = vectors_of(whole);
  vectors.arrays.clear();
  push_task(EK::SECTION_AT, node);
  if (sub != nullptr) push_bounds(*sub);
  for (s::size_t i = indexes.size(); i-- > 0;) {
    if (is_triplet(indexes[i])) continue;
    if ((vectors.dims >> i & 1) != 0) {
      // the VM reads INTEGERs of any kind
      FunType type = type_of(indexes[i]);
      vectors.arrays.push_back(push_array(
          indexes[i], type.type == TY::INTEGER ? type : WIDE, true));
      continue;
    }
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
  const Vectors& vectors = vectors_of(whole);
  for (s::size_t i = 0; i < indexes.size(); ++i) {
    if (is_triplet(indexes[i])) {
      along |= 1U << i;
    } else if ((vectors.dims >> i & 1) == 0) {
      pop_operand();
      ++pops;
    }
  }
  s::uint32_t array = subscripted_array(whole);
  s::uint32_t name = add_name(SymbolTable::key(whole.variable->name));
  if (vectors.dims == 0)
    return emit(Op::SECTION_AT,
                {product_array(node), array, along, given, name}, pops);
  need_bounds(mChunk.arrays[array]);
  emit(Op::SECTION_LIST,
       {static_cast<s::uint32_t>(vectors.arrays.size() + 6),
        product_array(node), array, along, given, name, vectors.dims}, pops);
  // they were found from the last one on
  for (s::size_t i = vectors.arrays.size(); i-- > 0;)
    append_word(vectors.arrays[i]);
  // copies of its elements, or a list of their places
  mTemps = true;
}

// Whether the elements of the section node lie one after the other whatever
// the values in it are, by gfortran's rules.
bool Compiler::simply_contiguous(const ASTNode* node) {
  // a copy
  if (has_vectors(node)) return true;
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
