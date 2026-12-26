#include <compiler.h>

#include <algorithm>
#include <utility>

#include <arith.h>
#include <parser_util.h>
#include <typing.h>

// Array constructors (ADR-063). The value of one is a temporary array, like
// that of a function (ADR-060): BUILD begins it, then the code of the items
// appends them in source order, an implied DO being a loop of that code. The
// variable of the loop is a hidden cell, which has its name in the items only.

namespace f77i {

namespace {

constexpr FunType WIDE(TY::INTEGER, 8);
// an extent that is not constant
constexpr s::uint64_t UNKNOWN = UINT64_MAX;

s::uint64_t multiply(s::uint64_t a, s::uint64_t b) {
  if (a == 0 or b == 0) return 0;
  s::uint64_t product = 0;
  return a == UNKNOWN or b == UNKNOWN or
                 __builtin_mul_overflow(a, b, &product)
             ? UNKNOWN : product;
}

s::uint64_t add(s::uint64_t a, s::uint64_t b) {
  s::uint64_t sum = 0;
  return a == UNKNOWN or b == UNKNOWN or __builtin_add_overflow(a, b, &sum)
      ? UNKNOWN : sum;
}

} // namespace

const ArrayConstructor& Compiler::constructor_of(const ASTNode* node) {
  return static_cast<const ArrayConstructor&>(*node);
}

// ------------------------------------------------------------------
// what it is
// ------------------------------------------------------------------

// The temporary array for the value of node; those of the arrays in it have
// been described.
s::uint32_t Compiler::describe_constructor(const ArrayConstructor& node) {
  // the parser takes none where a constant must be
  need_value();
  FunType type = type_of(&node);
  if (type.type == TY::UNKNOWN)
    unsupported("an array constructor of this type");
  check_type(type);
  s::uint64_t count = item_count(node, type);
  s::uint32_t index = add_temporary(type, 1);
  ArrayDesc& array = mChunk.arrays[index];
  array.name = "an array constructor";
  if (count > INT64_MAX) {
    array.adjustable = 1;
  } else {
    array.dims[0].upper = static_cast<s::int64_t>(count);
    array.dims[0].extent = count;
  }
  return index;
}

// The number of elements of node, whose type is type, UNKNOWN if it is not
// constant; checks the items and notes what each trip of the loops adds.
s::uint64_t Compiler::item_count(const ArrayConstructor& node, FunType type) {
  struct Level {
    const s::vector<ASTNode*>* items;
    const ImpliedDo* loop;    // nullptr for that of node
    s::uint64_t trips;
    s::uint64_t count;
    s::size_t next;
  };
  s::vector<Level> levels{Level{&node.items, nullptr, 1, 0, 0}};
  while (true) {
    Level& level = levels.back();
    if (level.next == level.items->size()) {
      s::uint64_t count = multiply(level.trips, level.count);
      if (level.loop != nullptr)
        mTripItems[level.loop] = level.count <= UINT32_MAX
            ? static_cast<s::uint32_t>(level.count) : 0;
      levels.pop_back();
      if (levels.empty()) return count;
      levels.back().count = add(levels.back().count, count);
      continue;
    }
    const ASTNode* item = (*level.items)[level.next++];
    if (auto* loop = dynamic_cast<const ImpliedDo*>(item)) {
      levels.push_back(Level{&loop->items, loop, trip_count(*loop), 0, 0});
      continue;
    }
    check_item(node, type, item);
    s::uint64_t elements = 1;
    if (first_array(item) != NO_ARRAY)
      for (s::uint64_t extent : extents({item}))
        elements = multiply(elements, extent);
    level.count = add(level.count, elements);
  }
}

// UNKNOWN if it is not constant.
s::uint64_t Compiler::trip_count(const ImpliedDo& loop) {
  s::size_t size = static_cast<const Var&>(*loop.variable).rtype.size;
  s::int64_t limits[3] = {0, 0, 1};
  bool known = true;
  const ASTNode* nodes[] = {loop.first, loop.last, loop.step};
  for (s::size_t i = 0; i < 3; ++i) {
    if (nodes[i] == nullptr) continue;
    require(nodes[i], {TY::INTEGER}, "a limit of an implied DO in an array "
            "constructor");
    auto value = constant_integer(nodes[i]);
    known = known and value;
    // DO_I converts them to the variable's type
    if (value) limits[i] = wrap_int(*value, size);
  }
  if (not known) return UNKNOWN;
  auto [first, last, step] = limits;
  if (step == 0) error("the step of an implied DO is zero");
  if (no_iterations(first, last, step)) return 0;
  return add(iterations(first, last, step), 1);
}

// gfortran: "Element in INTEGER(4) array constructor at (1) is REAL(4)",
// "Different CHARACTER lengths (1/2) in array constructor at (1)".
void Compiler::check_item(
    const ArrayConstructor& node,
    FunType type,
    const ASTNode* item)
{
  FunType own = type_of(item);
  if (node.typed) {
    if (not assignable(type.type, own.type) or own.type == TY::UNKNOWN)
      error("an item of type " + type_text(own) + " in an array constructor "
            "of type " + type_text(type));
    return;
  }
  if (own.type != type.type or
      (own.type != TY::CHARACTER and own.size != type.size))
    error("an item of type " + type_text(own) + " in an array constructor "
          "whose first item is " + type_text(type) + "; give the type of all, "
          "as in [REAL :: 1, 2.5]");
  if (own.size != type.size and not own.varlen and not type.varlen)
    error(different_lengths(type.size, own.size));
}

// ------------------------------------------------------------------
// code
// ------------------------------------------------------------------

// The code that computes the value of node.
void Compiler::push_constructor(const ArrayConstructor& node) {
  push_task(EK::BUILT, &node);
  push_items(node.items);
  push_task(EK::BUILD, &node);
  if (node.length != nullptr) push_visit_as(node.length, WIDE);
}

void Compiler::push_items(const s::vector<ASTNode*>& items) {
  for (s::size_t i = items.size(); i-- > 0;)
    push_task(EK::ITEM, items[i]);
}

void Compiler::begin_build(const ArrayConstructor& node) {
  s::uint32_t array = product_array(&node);
  mBuilds.push_back(Build{&node, array});
  if (node.length != nullptr) {
    pop_operand();
    emit(Op::SET_LENGTH, {mChunk.arrays[array].ref});
  }
  emit(Op::BUILD, {array, node.typed ? 1U : 0U});
}

void Compiler::finish_build() {
  emit(Op::BUILT, {mBuilds.back().array});
  mBuilds.pop_back();
  mTemps = true;
}

void Compiler::append_item(const ASTNode* item) {
  auto [node, array] = mBuilds.back();
  FunType type = mChunk.arrays[array].type;
  bool text = type.type == TY::CHARACTER;
  if (auto* loop = dynamic_cast<const ImpliedDo*>(item)) {
    push_task(EK::NEXT_TRIP, loop);
    push_items(loop->items);
    push_task(EK::TRIPS, loop);
    FunType index = static_cast<const Var&>(*loop->variable).rtype;
    if (loop->step != nullptr) push_visit_as(loop->step, index);
    else push_task(EK::DEFAULT, nullptr, index, 1);
    push_visit_as(loop->last, index);
    return push_visit_as(loop->first, index);
  }
  if (item->is_constructor()) {
    // its items are appended to this array, if they would be the same in one
    // of their own
    const ArrayConstructor& inner = constructor_of(item);
    FunType own = type_of(item);
    if (text ? not node->typed and not inner.typed
             : not inner.typed or
                   (own.type == type.type and own.size == type.size))
      return push_items(inner.items);
  }
  if (first_array(item) != NO_ARRAY) {
    push_task(EK::APPEND_ARRAY, item);
    s::size_t task = mTasks.size() - 1;
    FunType own = text ? type_of(item) : type;
    mTasks[task].count = push_array(item, own, false);
    return;
  }
  push_task(EK::APPEND, item);
  if (text) push_task(EK::VISIT, item);
  else push_visit_as(item, type);
}

void Compiler::append_scalar() {
  auto [node, array] = mBuilds.back();
  FunType type = pop_operand().type;
  if (type.type == TY::CHARACTER)
    return emit(Op::APPEND_S, {array, node->typed ? 1U : 0U});
  emit(Op::APPEND, {array}, static_cast<int>(slot_count(type)));
}

void Compiler::append_array(s::uint32_t source) {
  auto [node, array] = mBuilds.back();
  emit(Op::APPEND_ARRAY, {array, source, node->typed ? 1U : 0U});
}

// The operands are the first and the last value of the variable and the step.
void Compiler::open_trips(const ImpliedDo& loop) {
  for (int i = 0; i < 3; ++i)
    pop_operand();
  auto& var = static_cast<const Var&>(*loop.variable);
  // loops of a unit at the same depth are never active together, but those of
  // a statement function may run within any
  if (mUnit.trip_cells.size() == mTrips.size())
    mUnit.trip_cells.push_back(
        allocate("implied DO", WIDE, TripCells::SIZE));
  s::uint32_t cells = mUnit.trip_cells[mTrips.size()];
  s::string name = SymbolTable::key(var.name);
  Cell cell{var.rtype, cells, static_cast<s::uint32_t>(var.rtype.size), SCALAR,
            NO_REF};
  auto [it, inserted] = mFunctionCells.try_emplace(name, cell);
  Trips trips{.name = s::move(name), .cells = cells, .temps = mTemps};
  if (not inserted) trips.hidden = s::exchange(it->second, cell);
  mTemps = false;
  emit(Op::MARK, {cells + TripCells::MARK, mBuilds.back().array,
                  mTripItems.at(&loop)});
  trips.exit = emit_jump(Op::DO_I,
                         {cells, cells + TripCells::COUNT,
                          static_cast<s::uint32_t>(var.rtype.size)});
  trips.start = here();
  mTrips.push_back(s::move(trips));
}

void Compiler::close_trips(const ImpliedDo& loop) {
  Trips trips = s::move(mTrips.back());
  mTrips.pop_back();
  // what one trip needed besides the elements
  if (mTemps)
    emit(Op::FREE_TRIP,
         {trips.cells + TripCells::MARK, mBuilds.back().array});
  auto size = static_cast<s::uint32_t>(
      static_cast<const Var&>(*loop.variable).rtype.size);
  s::uint32_t count = trips.cells + TripCells::COUNT;
  if (size == 4) emit(Op::NEXT_I4, {trips.cells, count, trips.start});
  else emit(Op::NEXT_I, {trips.cells, count, size, trips.start});
  patch(trips.exit);
  mTemps = trips.temps or mTemps;
  if (trips.hidden) mFunctionCells.at(trips.name) = *trips.hidden;
  else mFunctionCells.erase(trips.name);
}

} // namespace f77i
