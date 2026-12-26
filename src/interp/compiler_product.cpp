#include <compiler.h>

#include <cassert>

#include <algorithm>

#include <arith.h>
#include <product_errors.h>
#include <typing.h>

// References to intrinsic functions whose value is an array (ADR-060). Each
// fills a temporary array before the loop over the elements begins, and is an
// array like others in it.

namespace f77i {

namespace {

constexpr FunType WIDE(TY::INTEGER, 8);
constexpr FunType FLAG(TY::LOGICAL, 1);
constexpr FunType FLAG4(TY::LOGICAL);
// an extent that is not constant
constexpr s::uint64_t UNKNOWN = UINT64_MAX;

const ASTNode* argument_at(const Call& node, s::size_t i) {
  return i < node.arguments.size() ? node.arguments[i] : nullptr;
}

} // namespace

// ------------------------------------------------------------------
// what is an array
// ------------------------------------------------------------------

// The intrinsic function that node is a reference to, if the value of some
// references to it is an array.
s::optional<IF> Compiler::array_function(const ASTNode* node) const {
  auto* call = dynamic_cast<const Call*>(node);
  if (call == nullptr or call->rtype.type == TY::VOID or
      call->known != nullptr or call->arguments.empty())
    return s::nullopt;
  s::string name = SymbolTable::key(call->name);
  s::optional<IF> f = intrinsic_function(name);
  if (not f or not may_be_array(*f) or mUnit.functions.contains(name) or
      not intrinsic(name))
    return s::nullopt;
  return f;
}

// The temporary array for the value of node, or that of a section; NO_ARRAY
// for a scalar and if node is neither. Those in the arguments of a reference
// and in the items of an array constructor are looked at before it.
s::uint32_t Compiler::product_array(const ASTNode* node) {
  if (auto it = mProducts.find(node); it != mProducts.end())
    return it->second.array;
  if (is_section(node)) {
    s::uint32_t array = describe_section(node);
    mProducts.emplace(node, Product{.array = array});
    return array;
  }
  if (node != nullptr and node->indexes_constructor())
    check_subscripts(indexing_of(node));
  if (not is_product(node)) return NO_ARRAY;
  s::vector<const ASTNode*> open{node};
  while (not open.empty()) {
    const ASTNode* next = open.back();
    s::size_t size = open.size();
    s::vector<const ASTNode*> below;
    if (next->is_constructor()) below = operands(next);
    else
      for (const ASTNode* argument :
           static_cast<const Call*>(next)->arguments)
        if (argument != nullptr) below.push_back(argument);
    while (not below.empty()) {
      const ASTNode* part = below.back();
      below.pop_back();
      if (is_product(part)) {
        if (not mProducts.contains(part)) open.push_back(part);
        continue;
      }
      s::vector<const ASTNode*> parts = element_operands(part);
      below.insert(below.end(), parts.begin(), parts.end());
    }
    if (open.size() != size) continue;
    open.pop_back();
    Product product;
    product.array = next->is_constructor()
        ? describe_constructor(constructor_of(next))
        : describe(static_cast<const Call&>(*next), *array_function(next));
    mProducts.emplace(next, product);
  }
  return mProducts.at(node).array;
}

// The extents of the arrays whose elements nodes have values for, which must
// have one shape.
s::vector<s::uint64_t> Compiler::extents(
    s::initializer_list<const ASTNode*> nodes)
{
  Elements shapes{.values = nullptr};
  s::vector<const ASTNode*> shared;
  for (const ASTNode* node : nodes)
    if (node != nullptr) add_operands(shapes, node, shared);
  s::vector<s::uint64_t> all;
  for (s::size_t i = 0; i < shapes.shape.size(); ++i) {
    const ArrayDesc& array = mChunk.arrays[shapes.shape[i]];
    all.push_back(array.is_fixed(i) ? array.dims[i].declared() : UNKNOWN);
  }
  return all;
}

s::uint32_t Compiler::add_product(
    const Call& node,
    s::span<const s::uint64_t> extents)
{
  FunType type = type_of(&node);
  check_type(type);
  s::uint32_t index = add_temporary(type, extents.size());
  ArrayDesc& array = mChunk.arrays[index];
  array.name = "the value of " + SymbolTable::key(node.name);
  for (s::size_t i = 0; i < extents.size(); ++i) {
    if (extents[i] == UNKNOWN) {
      array.adjustable |= 1U << i;
      continue;
    }
    array.dims[i].upper = static_cast<s::int64_t>(extents[i]);
    array.dims[i].extent = extents[i];
  }
  return index;
}

// An array with the shape of argument i of node, which has one. If it is the
// value of a function or a section whose shape is not constant, the task that
// computes it is pushed here if runs is set.
s::uint32_t Compiler::shape_array(const Call& node, s::size_t i, bool runs) {
  const ASTNode* argument = node.arguments[i];
  if (is_array(argument)) return first_array(argument);
  Elements shapes{.values = argument};
  s::vector<const ASTNode*> shared;
  if (not add_operands(shapes, argument, shared)) no_array(node, i);
  for (s::uint32_t index : shapes.arrays)
    if (not mChunk.arrays[index].temporary and
        not mChunk.arrays[index].section)
      return index;
  for (s::uint32_t index : shapes.arrays)
    if (mChunk.arrays[index].adjustable == 0) return index;
  if (runs)
    push_task(EK::PRODUCE, *s::ranges::find_if(shared, [&](auto* part) {
      return product_array(part) == shapes.arrays.front();
    }));
  return shapes.arrays.front();
}

// ------------------------------------------------------------------
// checks of arguments
// ------------------------------------------------------------------

s::string Compiler::argument_text(const Call& node, s::size_t i) {
  return "argument " + s::to_string(i + 1) + " of " + s::string(node.name);
}

// The argument i of node has rank dimensions.
void Compiler::check_rank(const Call& node, s::size_t i, s::size_t rank) {
  s::size_t given = rank_of(node.arguments[i]);
  if (given == rank) return;
  if (given == 0) no_array(node, i);
  error(argument_text(node, i) + " must be " +
        (rank == 0 ? s::string("a scalar")
                   : "an array with " + s::to_string(rank) +
                         (rank == 1 ? " dimension" : " dimensions")));
}

// A scalar INTEGER argument; its value if it is constant.
s::optional<s::int64_t> Compiler::scalar_argument(
    const Call& node,
    s::size_t i)
{
  const ASTNode* argument = node.arguments[i];
  require(argument, {TY::INTEGER}, argument_text(node, i));
  check_rank(node, i, 0);
  return constant_integer(argument);
}

// DIM, argument i of node, is one of rank dimensions: from 0, UNKNOWN if it
// is not constant, the first one if it is omitted.
s::uint64_t Compiler::dimension_argument(
    const Call& node,
    s::size_t i,
    s::size_t rank)
{
  if (argument_at(node, i) == nullptr) return 0;
  s::optional<s::int64_t> dim = scalar_argument(node, i);
  if (not dim) return UNKNOWN;
  if (*dim < 1 or static_cast<s::uint64_t>(*dim) > rank)
    error(no_dimension(*intrinsic_function(SymbolTable::key(node.name)),
                       *dim));
  return static_cast<s::uint64_t>(*dim - 1);
}

// Argument i has the type and kind of the first one; the lengths of texts
// that are constant may differ unless lengths is set.
void Compiler::same_kind(const Call& node, s::size_t i, bool lengths) {
  FunType first = type_of(node.arguments[0]);
  FunType type = type_of(node.arguments[i]);
  bool text = type.type == TY::CHARACTER;
  if (type.type == first.type and
      (type.size == first.size or
       (text and (not lengths or type.varlen or first.varlen))))
    return;
  error("arguments 1 and " + s::to_string(i + 1) + " of " +
        s::string(node.name) + " are " + type_text(first) + " and " +
        type_text(type) + ", not of one type and kind");
}

// Argument i, called what, is a scalar or has an element for each line along
// dim of the array with these extents.
void Compiler::check_line_argument(
    const Call& node,
    s::size_t i,
    s::string_view what,
    s::span<const s::uint64_t> extents,
    s::uint64_t dim)
{
  if (rank_of(node.arguments[i]) == 0) return;
  check_rank(node, i, extents.size() - 1);
  s::vector<s::uint64_t> own = this->extents({node.arguments[i]});
  if (dim == UNKNOWN) return;
  for (s::size_t d = 0; d < own.size(); ++d) {
    s::uint64_t wanted = extents[d < dim ? d : d + 1];
    if (own[d] != wanted and own[d] != UNKNOWN and wanted != UNKNOWN)
      error(line_mismatch(*intrinsic_function(SymbolTable::key(node.name)),
                          what, d + 1, own[d], wanted));
  }
}

// ------------------------------------------------------------------
// the shapes of the values
// ------------------------------------------------------------------

// The temporary array for the value of node, whose arguments are checked, or
// NO_ARRAY.
s::uint32_t Compiler::describe(const Call& node, IF f) {
  const s::vector<ASTNode*>& args = node.arguments;
  // others are checked where they are visited
  if (f == IF::LBOUND or f == IF::UBOUND) {
    s::size_t rank = rank_of(args[0]);
    if (rank == 0 or argument_at(node, 1) != nullptr) return NO_ARRAY;
    if (f == IF::UBOUND or not is_array(args[0])) extents({args[0]});
    check_bounds(node, f);
    s::uint64_t extent = rank;
    return add_product(node, s::span(&extent, 1));
  }
  if (is_reduction(f)) {
    s::size_t rank = rank_of(args[0]);
    const ASTNode* dim = array_argument(node, "DIM");
    if (rank == 0 or (dim == nullptr ? not is_location(f) : rank == 1))
      return NO_ARRAY;
    check_arguments(node, intrinsic(node.name)->get());
    s::uint64_t extent = rank;
    s::vector<s::uint64_t> shape =
        extents({args[0], array_argument(node, "MASK")});
    if (dim == nullptr) return add_product(node, s::span(&extent, 1));
    auto place = s::ranges::find(args, dim) - args.begin();
    return add_product(
        node, without_dimension(
                  shape, dimension_argument(
                             node, static_cast<s::size_t>(place), rank)));
  }
  if (f == IF::TRANSFER and argument_at(node, 2) == nullptr and
      rank_of(args[1]) == 0)
    return NO_ARRAY;
  check_arguments(node, intrinsic(node.name)->get());
  return add_product(node, value_extents(node, f));
}

// gfortran: "Result of SHAPE overflows its kind"; f is this, LBOUND or
// UBOUND. Bounds that are not constant wrap around at run time.
void Compiler::check_bounds(const Call& node, IF f) {
  const ASTNode* argument = node.arguments[0];
  const ArrayDesc& array = mChunk.arrays[first_array(argument)];
  if (array.adjustable != 0 or array.open) return;
  FunType type = type_of(&node);
  for (const ArrayDim& dim : array.dims) {
    auto value = static_cast<s::int64_t>(dim.declared());
    if (is_array(argument) and value != 0)
      value = f == IF::LBOUND ? dim.lower : f == IF::UBOUND ? dim.upper : value;
    else if (f == IF::LBOUND)
      value = 1;
    if (value != wrap_int(value, type.size))
      bad_constant("the value of " + s::string(node.name) +
                   " exceeds the range of " + type_text(type));
  }
}

s::vector<s::uint64_t> Compiler::without_dimension(
    s::vector<s::uint64_t> extents,
    s::uint64_t dim)
{
  if (dim != UNKNOWN) {
    extents.erase(extents.begin() + static_cast<s::ptrdiff_t>(dim));
    return extents;
  }
  return s::vector<s::uint64_t>(extents.size() - 1, UNKNOWN);
}

// The extents of the value of a function that is always an array, and the
// checks of its arguments.
s::vector<s::uint64_t> Compiler::value_extents(const Call& node, IF f) {
  const s::vector<ASTNode*>& args = node.arguments;
  switch (f) {
  case IF::MATMUL: {
    FunType types[2] = {type_of(args[0]), type_of(args[1])};
    if ((types[0].type == TY::LOGICAL) != (types[1].type == TY::LOGICAL))
      error("arguments of " + s::string(node.name) + " are " +
            type_text(types[0]) + " and " + type_text(types[1]));
    s::size_t ranks = 0;
    for (s::size_t i = 0; i < 2; ++i) {
      s::size_t rank = rank_of(args[i]);
      if (rank == 0) no_array(node, i);
      if (rank > 2)
        error(argument_text(node, i) +
              " must be an array with one or two dimensions");
      ranks += rank;
    }
    if (ranks == 2)
      error("one argument of " + s::string(node.name) +
            " must be an array with two dimensions");
    s::vector<s::uint64_t> a = extents({args[0]});
    s::vector<s::uint64_t> b = extents({args[1]});
    if (a.back() != b.front() and a.back() != UNKNOWN and
        b.front() != UNKNOWN)
      error(factor_mismatch(a.back(), b.front()));
    a.pop_back();
    a.insert(a.end(), b.begin() + 1, b.end());
    return a;
  }

  case IF::TRANSPOSE: {
    check_rank(node, 0, 2);
    s::vector<s::uint64_t> shape = extents({args[0]});
    s::ranges::reverse(shape);
    return shape;
  }

  case IF::RESHAPE: {
    if (rank_of(args[0]) == 0) no_array(node, 0);
    extents({args[0]});
    require(args[1], {TY::INTEGER}, argument_text(node, 1));
    check_rank(node, 1, 1);
    s::uint64_t rank = extents({args[1]}).front();
    if (rank == UNKNOWN)
      error(argument_text(node, 1) + " must have a constant number of "
            "elements");
    if (rank == 0 or rank > MAX_RANK)
      error(argument_text(node, 1) + " has " + s::to_string(rank) +
            " elements, not 1 to " + s::to_string(MAX_RANK));
    if (argument_at(node, 2) != nullptr) {
      if (rank_of(args[2]) == 0) no_array(node, 2);
      extents({args[2]});
      same_kind(node, 2, false);
    }
    if (argument_at(node, 3) != nullptr) {
      require(args[3], {TY::INTEGER}, argument_text(node, 3));
      check_rank(node, 3, 1);
      s::uint64_t count = extents({args[3]}).front();
      if (count != UNKNOWN and count != rank)
        error("arguments 2 and 4 of " + s::string(node.name) + " have " +
              s::to_string(rank) + " and " + s::to_string(count) +
              " elements");
    }
    s::vector<s::uint64_t> shape(static_cast<s::size_t>(rank), UNKNOWN);
    // RESHAPE reports what is negative
    if (auto known = known_integers(args[1]);
        known and s::ranges::min(*known) >= 0)
      s::ranges::copy(*known, shape.begin());
    return shape;
  }

  case IF::SPREAD: {
    s::vector<s::uint64_t> shape;
    if (rank_of(args[0]) != 0) shape = extents({args[0]});
    if (shape.size() == MAX_RANK)
      error(argument_text(node, 0) + " has already " +
            s::to_string(MAX_RANK) + " dimensions");
    s::uint64_t dim = dimension_argument(node, 1, shape.size() + 1);
    s::optional<s::int64_t> copies = scalar_argument(node, 2);
    if (dim == UNKNOWN)
      return s::vector<s::uint64_t>(shape.size() + 1, UNKNOWN);
    shape.insert(shape.begin() + static_cast<s::ptrdiff_t>(dim),
                 copies ? static_cast<s::uint64_t>(
                              s::max<s::int64_t>(*copies, 0))
                        : UNKNOWN);
    return shape;
  }

  case IF::PACK: {
    if (rank_of(args[0]) == 0) no_array(node, 0);
    require(args[1], {TY::LOGICAL}, argument_text(node, 1));
    extents({args[0], args[1]});
    if (argument_at(node, 2) == nullptr) return {UNKNOWN};
    check_rank(node, 2, 1);
    same_kind(node, 2, false);
    return extents({args[2]});
  }

  case IF::UNPACK:
    check_rank(node, 0, 1);
    extents({args[0]});
    require(args[1], {TY::LOGICAL}, argument_text(node, 1));
    if (rank_of(args[1]) == 0) no_array(node, 1);
    same_kind(node, 2, false);
    return extents({args[1], args[2]});

  case IF::CSHIFT: case IF::EOSHIFT: {
    if (rank_of(args[0]) == 0) no_array(node, 0);
    s::vector<s::uint64_t> shape = extents({args[0]});
    s::uint64_t dim =
        dimension_argument(node, f == IF::CSHIFT ? 2 : 3, shape.size());
    require(args[1], {TY::INTEGER}, argument_text(node, 1));
    check_line_argument(node, 1, "SHIFT", shape, dim);
    if (f == IF::EOSHIFT and argument_at(node, 2) != nullptr) {
      same_kind(node, 2, true);
      check_line_argument(node, 2, "BOUNDARY", shape, dim);
    }
    return shape;
  }

  case IF::SHAPE:
    if (rank_of(args[0]) == 0) {
      // a DIMENSION statement may follow
      auto* var = dynamic_cast<const Var*>(without_parens(args[0]));
      auto sym = var != nullptr ? mUnit.symbols->find(var->name) : s::nullopt;
      if (var != nullptr and
          not (sym and (sym->get().used or sym->get().is_param())))
        need_value();
      return {0};
    }
    extents({args[0]});
    check_bounds(node, f);
    return {rank_of(args[0])};

  case IF::TRANSFER: {
    s::uint64_t source = 1;
    if (rank_of(args[0]) != 0)
      for (s::uint64_t extent : extents({args[0]}))
        source = extent == UNKNOWN or source == UNKNOWN or
                         __builtin_mul_overflow(source, extent, &source)
                     ? UNKNOWN : source;
    if (rank_of(args[1]) != 0) extents({args[1]});
    if (argument_at(node, 2) != nullptr) {
      s::optional<s::int64_t> size = scalar_argument(node, 2);
      if (size and *size < 0)
        error("SIZE of TRANSFER is " + s::to_string(*size));
      return {size ? static_cast<s::uint64_t>(*size) : UNKNOWN};
    }
    FunType from = type_of(args[0]);
    FunType to = type_of(args[1]);
    if (source == UNKNOWN or from.varlen or to.varlen or
        __builtin_mul_overflow(source, from.size, &source))
      return {UNKNOWN};
    if (to.size == 0) return {0};
    return {source / to.size + (source % to.size != 0)};
  }

  default:
    unsupported(quoted(node.name));
  }
}

// ------------------------------------------------------------------
// code
// ------------------------------------------------------------------

void Compiler::push_scalar(const ASTNode* node, FunType type, s::size_t none) {
  if (node == nullptr) push_task(EK::DEFAULT, nullptr, type, none);
  else push_visit_as(node, type);
}

// A Ref to the value of node, or zeros.
void Compiler::push_value(const ASTNode* node) {
  if (node != nullptr) {
    push_task(EK::ARG_VALUE, node);
    return push_task(EK::VISIT, node);
  }
  push_task(EK::DEFAULT, nullptr, WIDE, 0);
  push_task(EK::DEFAULT, nullptr, WIDE, 0);
}

// The index of an array with the mask's values; NO_ARRAY for a scalar one,
// which becomes a slot.
s::uint32_t Compiler::push_mask(const ASTNode* mask) {
  bool array = mask != nullptr and first_array(mask) != NO_ARRAY;
  push_scalar(array ? nullptr : mask, FLAG4, 1);
  return array ? push_array(mask, FLAG) : NO_ARRAY;
}

// The arguments of node and then what computes its value.
void Compiler::visit_product(const Call& node) {
  const s::vector<ASTNode*>& args = node.arguments;
  IF f = *array_function(&node);
  Product& product = mProducts.at(&node);
  FunType result = mChunk.arrays[product.array].type;
  auto given = [&](s::size_t i) { return argument_at(node, i); };
  auto is_scalar = [&](s::size_t i) {
    return given(i) != nullptr and first_array(given(i)) == NO_ARRAY;
  };
  // an array argument with values of its own type
  auto push = [&](s::size_t i) {
    return given(i) == nullptr or is_scalar(i)
        ? NO_ARRAY : push_array(given(i), type_of(given(i)));
  };
  // where the cells for arguments and the slots start
  push_operand(FunType(TY::VOID), mChunk.code.size(), mDepth);
  mOperands.back().value.integer = mUnit.args;
  s::array<s::uint32_t, 4> arrays{NO_ARRAY, NO_ARRAY, NO_ARRAY, NO_ARRAY};
  // the tasks run in the reverse order
  push_task(EK::PRODUCED, &node);
  switch (f) {
  case IF::MATMUL: {
    FunType type = result.type == TY::LOGICAL ? FLAG : result;
    product.bits = 0;
    for (s::size_t i = 2; i-- > 0;) {
      const ASTNode* factor = args[i];
      if (const ASTNode* matrix = transposed(factor, type)) {
        factor = matrix;
        product.bits |= i == 0 ? PRODUCE_TRANSPOSED_A : PRODUCE_TRANSPOSED_B;
      }
      arrays[i] = push_array(factor, type, false);
    }
  }

  break; case IF::RESHAPE:
    if (given(3) != nullptr) arrays[3] = push_array(args[3], WIDE);
    arrays[2] = push(2);
    arrays[1] = push_array(args[1], WIDE);
    arrays[0] = push(0);

  break; case IF::TRANSPOSE:
    arrays[0] = push(0);

  break; case IF::SPREAD:
    push_visit_as(args[2], WIDE);
    push_visit_as(args[1], WIDE);
    arrays[0] = push(0);
    push_value(is_scalar(0) ? args[0] : nullptr);

  break; case IF::PACK:
    arrays[2] = push(2);
    arrays[1] = push_mask(args[1]);
    arrays[0] = push(0);

  break; case IF::UNPACK:
    arrays[2] = push(2);
    push_value(is_scalar(2) ? args[2] : nullptr);
    arrays[1] = push_array(args[1], FLAG);
    arrays[0] = push(0);

  break; case IF::CSHIFT: case IF::EOSHIFT: {
    push_scalar(given(f == IF::CSHIFT ? 2 : 3), WIDE, 1);
    if (f == IF::EOSHIFT) {
      arrays[2] = push(2);
      push_value(is_scalar(2) ? args[2] : nullptr);
    }
    bool scalar = is_scalar(1);
    push_scalar(scalar ? args[1] : nullptr, WIDE, 0);
    if (not scalar) arrays[1] = push_array(args[1], WIDE);
    arrays[0] = push(0);
  }

  break; case IF::SHAPE: case IF::LBOUND: case IF::UBOUND:
    if (is_scalar(0)) break;
    product.bits = is_array(args[0]) ? 0 : PRODUCE_EXPRESSION;
    // the lower bounds of a section are 1
    arrays[0] = shape_array(node, 0,
                            f != IF::LBOUND or not is_section(args[0]));
    if (const ArrayDesc& array = mChunk.arrays[arrays[0]];
        not array.temporary and not array.section)
      need_bounds(array);

  break; case IF::TRANSFER:
    product.bits = given(2) != nullptr ? PRODUCE_SIZED : 0;
    push_scalar(given(2), WIDE, 0);
    arrays[0] = push(0);
    push_value(is_scalar(0) ? args[0] : nullptr);
    if (result.type == TY::CHARACTER) visit_len(args[1], WIDE);
    else push_task(EK::DEFAULT, nullptr, WIDE, result.size);

  break; default:
    push_reduction(node, f, product, arrays);
  }
  product.arguments = arrays;
}

// The matrix that node, an argument of MATMUL with values of type, is the
// transposed one of, if gfortran does not make a copy either.
const ASTNode* Compiler::transposed(const ASTNode* node, FunType type) {
  auto f = array_function(node);
  if (not f or *f != IF::TRANSPOSE) return nullptr;
  const ASTNode* matrix = static_cast<const Call*>(node)->arguments[0];
  // gfortran drops pairs of TRANSPOSE
  while (array_function(matrix) == IF::TRANSPOSE) {
    const ASTNode* once = static_cast<const Call*>(matrix)->arguments[0];
    if (array_function(once) != IF::TRANSPOSE) break;
    matrix = static_cast<const Call*>(once)->arguments[0];
  }
  FunType own = type_of(matrix);
  if (own.type != type.type or own.size != type.size or
      own.type == TY::INTEGER or own.type == TY::LOGICAL)
    return nullptr;
  if (names_array(matrix)) return matrix;
  // those that gfortran calls its library for
  auto inner = array_function(matrix);
  if (not inner or *inner == IF::TRANSPOSE or
      ((*inner == IF::SUM or *inner == IF::PRODUCT) and
       not calls_library(static_cast<const Call&>(*matrix))))
    return nullptr;
  return matrix;
}

// Whether gfortran's library computes a reduction along a dimension: SUM and
// PRODUCT only if DIM is not constant.
bool Compiler::calls_library(const Call& node) {
  const ASTNode* dim = array_argument(node, "DIM");
  auto place = s::ranges::find(node.arguments, dim) - node.arguments.begin();
  return not scalar_argument(node, static_cast<s::size_t>(place));
}

// The arguments of a reduction whose value is an array.
void Compiler::push_reduction(
    const Call& node,
    IF f,
    Product& product,
    s::array<s::uint32_t, 4>& arrays)
{
  const ASTNode* values = node.arguments[0];
  const ASTNode* dim = array_argument(node, "DIM");
  const ASTNode* mask = array_argument(node, "MASK");
  FunType result = mChunk.arrays[product.array].type;
  FunType type = reduction_type(f, node);
  s::optional<s::uint32_t> native = find_native(f, type, result);
  if (not native)
    unsupported(quoted(node.name) + " of arrays of these types");
  product.native = *native;
  bool fused = f == IF::NORM2 or
               (f == IF::PRODUCT and result.type == TY::COMPLEX and
                calls_library(node));
  product.bits = fused ? PRODUCE_FUSED : 0;

  if (is_location(f)) push_scalar(array_argument(node, "BACK"), FLAG4, 0);
  bool masked = mask != nullptr and first_array(mask) != NO_ARRAY;
  if (f == IF::FINDLOC) {
    // the comparison has the mask, if it is an array
    push_scalar(masked ? nullptr : mask, FLAG4, 1);
    push_scalar(dim, WIDE, 0);
    arrays[0] = add_temporary(type, rank_of(values));
    push_function(EK::MAKE_ARRAY, f, type, arrays[0]);
    mTasks.back().node = &node;
    return;
  }
  if (not masked or is_array(values) or product_array(values) != NO_ARRAY) {
    arrays[1] = push_mask(mask);
    push_scalar(dim, WIDE, 0);
    arrays[0] = push_array(values, type);
    return;
  }
  // only the values that the mask selects are computed, as for MAXLOC of all
  push_scalar(nullptr, FLAG4, 1);
  push_scalar(dim, WIDE, 0);
  arrays[0] = add_temporary(type, rank_of(values));
  arrays[1] = add_temporary(FLAG, rank_of(values));
  push_function(EK::MAKE_ARRAY, IF::MAXLOC, type, arrays[0]);
  mTasks.back().node = &node;
}

void Compiler::finish_product(const Call& node) {
  const Product& product = mProducts.at(&node);
  // the operand that visit_product pushed, below those of the arguments
  s::size_t start = mOperands.size();
  while (mOperands[start - 1].type.type != TY::VOID)
    --start;
  mUnit.args = static_cast<s::size_t>(mOperands[start - 1].value.integer);
  s::size_t depth = mOperands[start - 1].depth;
  mOperands.erase(mOperands.begin() + static_cast<s::ptrdiff_t>(start - 1),
                  mOperands.end());
  IF f = *array_function(&node);
  assert(mDepth == depth + product_slots(f));
  const s::array<s::uint32_t, 4>& arrays = product.arguments;
  emit(Op::PRODUCE,
       {static_cast<s::uint32_t>(f), product.array, product.native,
        product.bits, arrays[0], arrays[1], arrays[2], arrays[3]},
       static_cast<int>(mDepth - depth));
  mTemps = true;
}

} // namespace f77i
