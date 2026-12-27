#include <compiler.h>

#include <algorithm>

// Array expressions: loops over the elements of the arrays in them, each of
// which computes the whole expression for one element (ADR-059).

namespace f77i {

namespace {

constexpr FunType WIDE(TY::INTEGER, 8);
constexpr FunType FLAG(TY::LOGICAL, 1);
constexpr FunType FLAG4(TY::LOGICAL);

bool same_values(FunType a, FunType b) {
  return a.type == b.type and a.size == b.size and not a.varlen and
         not b.varlen;
}

} // namespace

// ------------------------------------------------------------------
// what an expression has arrays of
// ------------------------------------------------------------------

const ASTNode* Compiler::without_parens(const ASTNode* node) {
  auto* unary = dynamic_cast<const UnaryOp*>(node);
  while (unary != nullptr and unary->op == UOP::PAREN) {
    node = unary->expr;
    unary = dynamic_cast<const UnaryOp*>(node);
  }
  return node;
}

// The argument of an intrinsic function that name is the keyword of, if it is
// given.
const ASTNode* Compiler::array_argument(const Call& node, s::string_view name) {
  s::span<const DummyInfo> dummies = array_dummies(node.name);
  for (s::size_t i = 1; i < s::min(dummies.size(), node.arguments.size()); ++i)
    if (dummies[i].name == name) return node.arguments[i];
  return nullptr;
}

// Whether a reference with array arguments has a value for each element.
bool Compiler::is_elemental(const Call& node) const {
  if (node.rtype.type == TY::VOID or node.known != nullptr or
      mUnit.functions.contains(SymbolTable::key(node.name)))
    return false;
  auto info = intrinsic(node.name);
  if (not info or info->get().array or info->get().inquiry) return false;
  s::string name = SymbolTable::key(node.name);
  // gfortran: "'i' argument of 'and' intrinsic at (1) must be a scalar"
  for (s::string_view scalar : {"AND", "OR", "XOR", "COMPLEX"})
    if (name == scalar) return false;
  s::optional<IF> f = intrinsic_function(name);
  if (not f or uses_state(*f)) return false;
  switch (*f) {
  case IF::INQUIRY: case IF::SIZEOF: case IF::TRANSFER: case IF::LOC:
  case IF::RAND: case IF::IRAND: case IF::ELAPSED: case IF::DTIME:
  case IF::REPEAT: case IF::TRIM: case IF::NEW_LINE:
  case IF::SELECTED_CHAR_KIND: case IF::SELECTED_INT_KIND:
  case IF::SELECTED_REAL_KIND: case IF::SELECTED_LOGICAL_KIND:
    return false;

  default:
    return not may_be_array(*f);
  }
}

// The operands of node whose values for an element make the one of node: none
// of what has one value for all of them, or is an array itself.
s::vector<const ASTNode*> Compiler::element_operands(
    const ASTNode* node) const
{
  auto* call = dynamic_cast<const Call*>(node);
  if (call == nullptr) {
    if (dynamic_cast<const BinaryOp*>(node) == nullptr and
        dynamic_cast<const UnaryOp*>(node) == nullptr)
      return {};
    return operands(node);
  }
  s::vector<const ASTNode*> below;
  if (not is_elemental(*call)) return below;
  // not the type that MOLD has, nor a KIND
  auto kind = intrinsic(call->name)->get().kind_index;
  bool mold = same_name(call->name, "OUT_OF_RANGE");
  for (s::size_t i = 0; i < call->arguments.size(); ++i)
    if (call->arguments[i] != nullptr and not (mold and i == 1) and
        (kind == 0 or i < kind))
      below.push_back(call->arguments[i]);
  return below;
}

// The nodes of an expression in source order, without what is below a node
// whose value is no matter of elements: a reference to a procedure, an array
// element.
s::vector<Compiler::Part> Compiler::parts(const ASTNode* node) {
  s::vector<Part> all;
  s::vector<Part> open{Part{node, 0, false}};
  while (not open.empty()) {
    Part part = open.back();
    open.pop_back();
    part.array = element_array(part.node) != NO_ARRAY;
    auto index = static_cast<s::uint32_t>(all.size());
    all.push_back(part);
    if (part.array) continue;
    s::vector<const ASTNode*> below = element_operands(part.node);
    for (s::size_t i = below.size(); i-- > 0;)
      open.push_back(Part{below[i], index, false});
  }
  for (s::size_t i = all.size(); i-- > 1;)
    if (all[i].array) all[all[i].parent].array = true;
  return all;
}

s::uint32_t Compiler::first_array(const ASTNode* node) {
  if (dynamic_cast<const BinaryOp*>(node) == nullptr and
      dynamic_cast<const UnaryOp*>(node) == nullptr and
      dynamic_cast<const Call*>(node) == nullptr)
    return element_array(node);
  for (const Part& part : parts(node))
    if (part.array)
      if (s::uint32_t array = element_array(part.node); array != NO_ARRAY)
        return array;
  return NO_ARRAY;
}

// The array that node itself is: a variable, or the value of a function.
s::uint32_t Compiler::element_array(const ASTNode* node) {
  if (not is_array(node)) return product_array(node);
  auto& var = static_cast<const Var&>(*node);
  if (is_function_dummy(var.name)) return NO_ARRAY;
  return cell(var.name, var.rtype).array;
}

// The array fits those of the loop so far, as far as constant bounds tell;
// ELEMENTS checks the others.
void Compiler::conform(Elements& loop, s::uint32_t index) const {
  const ArrayDesc& array = mChunk.arrays[index];
  if (loop.shape.empty()) loop.shape.assign(array.dims.size(), index);
  const ArrayDesc& first = mChunk.arrays[loop.shape.front()];
  if (first.dims.size() != array.dims.size())
    error((first.section or array.section ? "" : "the arrays ") +
          array_text(first) + " and " + array_text(array) +
          " in one expression have " + s::to_string(first.dims.size()) +
          " and " + s::to_string(array.dims.size()) + " dimensions");
  for (s::size_t i = 0; i < array.dims.size(); ++i) {
    if (not array.is_fixed(i)) continue;
    const ArrayDesc& other = mChunk.arrays[loop.shape[i]];
    s::uint64_t m = other.dims[i].declared();
    s::uint64_t n = array.dims[i].declared();
    if (other.is_fixed(i) and m != n)
      error(different_shapes(other, array, i, m, n));
    loop.shape[i] = index;
  }
}

// Adds the arrays of node to the loop, and to shared what is computed before
// it: what has one value for all elements, the arrays that functions give.
// False if there are no arrays.
bool Compiler::add_operands(
    Elements& loop,
    const ASTNode* node,
    s::vector<const ASTNode*>& shared)
{
  s::vector<Part> nodes = parts(node);
  if (not nodes.front().array) return false;
  for (const Part& part : nodes) {
    if (not part.array) {
      if (nodes[part.parent].array and
          dynamic_cast<const Lit*>(part.node) == nullptr)
        shared.push_back(part.node);
    } else if (s::uint32_t index = element_array(part.node);
               index != NO_ARRAY) {
      if (is_array(part.node)) array_index(*part.node);
      else shared.push_back(part.node);
      if (not loop.cursors.emplace(index, 0).second) continue;
      conform(loop, index);
      loop.arrays.push_back(index);
    }
  }
  return true;
}

// ------------------------------------------------------------------
// the loop
// ------------------------------------------------------------------

// Tasks that compute what the elements share and then begin the loop. They
// leave a value of the expression as an operand, for code that end_loop
// follows, or if there is a target store it and end the loop.
void Compiler::open_elements(Elements loop) {
  s::vector<const ASTNode*> shared;
  loop.args = mUnit.args;
  if (loop.target != NO_ARRAY and not mChunk.arrays[loop.target].temporary)
    conform(loop, loop.target);
  if (not add_operands(loop, loop.values, shared)) assert(false);
  if (loop.wanted != nullptr) {
    if (first_array(loop.wanted) != NO_ARRAY)
      error("argument 2 of FINDLOC must be a scalar");
    if (dynamic_cast<const Lit*>(loop.wanted) == nullptr)
      shared.push_back(loop.wanted);
  }
  const ASTNode* mask = loop.mask;
  bool scalar = mask != nullptr and first_array(mask) == NO_ARRAY;
  if (scalar) {
    loop.mask = nullptr;
    loop.flags = NO_ARRAY;
  }
  s::uint32_t flags = loop.flags;
  if (loop.mask != nullptr and flags == NO_ARRAY)
    add_operands(loop, mask, shared);
  // If a scalar mask is .FALSE. the length of texts still counts, and what
  // they share is computed for it, as in gfortran; for other types nothing is.
  bool text = type_of(loop.values).type == TY::CHARACTER;
  mElements.push_back(s::move(loop));
  const ASTNode* target = mElements.back().section;
  push_task(EK::LOOP, nullptr);
  for (s::size_t i = shared.size(); i-- > 0;)
    push_vector_gather(shared[i]);
  if (target != nullptr) push_section_place(target);
  if (scalar and text) {
    push_task(EK::WHEN, mask);
    push_task(EK::VISIT, mask);
  }
  if (flags != NO_ARRAY) push_task(EK::MAKE_ARRAY, mask, FLAG, flags);
  for (s::size_t i = shared.size(); i-- > 0;) {
    if (is_section(shared[i])) {
      push_section_place(shared[i]);
    } else if (product_array(shared[i]) != NO_ARRAY) {
      push_task(EK::PRODUCE, shared[i]);
    } else {
      push_task(EK::SHARED, shared[i]);
      push_task(EK::VISIT, shared[i]);
    }
  }
  if (target != nullptr) push_section(target);
  for (s::size_t i = shared.size(); i-- > 0;)
    if (is_section(shared[i])) push_section(shared[i]);
  if (scalar and not text) {
    push_task(EK::WHEN, mask);
    push_task(EK::VISIT, mask);
  }
}

// The loop that gives a temporary array its values.
void Compiler::make_array(const ExprTask& task) {
  Elements loop{.values = task.node};
  loop.type = task.type;
  loop.target = static_cast<s::uint32_t>(task.count);
  if (task.function != IF::CONVERT) {
    auto& call = static_cast<const Call&>(*task.node);
    loop.values = call.arguments[0];
    loop.mask = array_argument(call, "MASK");
    // PRODUCE looks at a scalar one
    if (loop.mask != nullptr and product_array(task.node) != NO_ARRAY and
        first_array(loop.mask) == NO_ARRAY)
      loop.mask = nullptr;
    if (task.function == IF::FINDLOC) loop.wanted = call.arguments[1];
    loop.packed = not is_location(task.function);
    if (loop.mask != nullptr and not loop.packed and loop.wanted == nullptr)
      loop.flags = loop.target + 1;
  }
  open_elements(s::move(loop));
}

// Keeps the value of node for the loop: constants need no code.
void Compiler::share_operand(const ASTNode* node) {
  Operand value = pop_operand();
  Elements& loop = mElements.back();
  if (value.kind == OK::CONSTANT) {
    drop(value);
  } else {
    check_type(value.type);
    value.value.text = shared_cell();
    if (value.type.type != TY::CHARACTER) {
      emit_store(Place{value.type, PK::FIXED, value.value.text, NO_REF});
    } else {
      // a copy: the target may have the characters
      if (loop.target != NO_ARRAY and
          not mChunk.arrays[loop.target].temporary) {
        emit(Op::ARG_TEXT);
        emit(Op::REF_TEXT);
        mTemps = true;
      }
      emit(Op::STORE_16, {value.value.text});
    }
    value.kind = OK::STORED;
  }
  loop.shared.emplace(node, value);
}

// The cells for the count of a loop and that many cursors.
s::uint32_t Compiler::element_cells(s::size_t cursors) {
  if (mUnit.element_cells == NO_CELLS or cursors > mUnit.cursors) {
    if (cursors > UINT32_MAX / (2 * ElementCells::CURSOR))
      error("too many arrays in an expression");
    mUnit.cursors = s::max(static_cast<s::uint32_t>(cursors),
                           2 * mUnit.cursors);
    mUnit.element_cells = allocate(
        "elements", WIDE, ElementCells::cursor(0, mUnit.cursors));
  }
  return mUnit.element_cells;
}

// The operand is a scalar mask: if it is .FALSE., the temporary array has no
// elements, but their length.
void Compiler::finish_when() {
  Elements& loop = mElements.back();
  set_text_length(loop);
  pop_operand();
  loop.unless = emit_jump(Op::JUMP_FALSE);
}

void Compiler::begin_loop() {
  Elements& loop = mElements.back();
  if (loop.flags != NO_ARRAY) loop.arrays.push_back(loop.flags);
  loop.cells = element_cells(loop.arrays.size() + 1);
  if (loop.unless == 0) set_text_length(loop);
  if (loop.arrays.size() > INT32_MAX / 2) error("too many arrays");
  emit(Op::ELEMENTS,
       {static_cast<s::uint32_t>(loop.arrays.size() + 3), loop.cells,
        loop.target, 0});
  loop.exit = mChunk.code.size() - 1;
  for (s::size_t i = 0; i < loop.arrays.size(); ++i) {
    append_word(loop.arrays[i]);
    loop.cursors[loop.arrays[i]] = ElementCells::cursor(loop.cells, i + 1);
  }
  loop.start = here();
  loop.active = true;
  loop.temps = mTemps;
  mTemps = false;
  if (loop.target == NO_ARRAY) return push_task(EK::VISIT, loop.values);
  push_task(EK::STORE, nullptr);
  if (loop.wanted != nullptr) {
    // gfortran converts the value to the array's type: 2.5 finds the INTEGER 2
    FunType type = type_of(loop.values);
    push_task(EK::EQUAL, nullptr);
    push_visit_as(loop.wanted, type);
    push_task(EK::VISIT, loop.values);
  } else {
    push_visit_as(loop.values, loop.type);
  }
  if (loop.flags != NO_ARRAY) {
    load_element(loop.cursors.at(loop.flags), FLAG, NO_REF);
    finish_select();
  } else if (loop.mask != nullptr) {
    push_task(EK::SELECT, loop.mask);
    push_task(EK::VISIT, loop.mask);
  }
}

// A .FALSE. of the mask is the value of FINDLOC's comparison.
void Compiler::finish_select() {
  Elements& loop = mElements.back();
  pop_operand();
  loop.skip = emit_jump(loop.wanted != nullptr ? Op::AND : Op::JUMP_FALSE);
}

void Compiler::finish_equal() {
  bool logical = mOperands.back().type.type == TY::LOGICAL;
  finish_comparison(logical ? BOP::EQV : BOP::EQ, FLAG);
}

void Compiler::store_element() {
  Elements& loop = mElements.back();
  const ArrayDesc& target = mChunk.arrays[loop.target];
  Operand value = pop_operand();
  if (loop.wanted != nullptr and loop.mask != nullptr) patch(loop.skip);
  s::uint32_t cursor = ElementCells::cursor(loop.cells, 0);
  if (value.hollerith) pad_hollerith(value);
  emit(Op::LOAD_8, {cursor});
  if (target.type.type != TY::CHARACTER) {
    emit_store(Place{target.type, PK::COMPUTED, 0, NO_REF});
  } else {
    emit_load(Place{target.type, PK::COMPUTED, 0, target.ref});
    emit(Op::STORE_S);
  }
  if (loop.packed and loop.mask != nullptr) emit(Op::STEP, {cursor});
  if (loop.wanted == nullptr and loop.mask != nullptr) patch(loop.skip);
  end_loop();
}

void Compiler::end_loop() {
  Elements& loop = mElements.back();
  bool target = loop.target != NO_ARRAY;
  bool temporary = target and mChunk.arrays[loop.target].temporary;
  bool packed = loop.packed and loop.mask != nullptr;
  // the first cursor to step
  s::size_t first = target and not packed ? 0 : 1;
  emit(Op::NEXT_ELEMENTS,
       {loop.cells, ElementCells::cursor(loop.cells, first),
        static_cast<s::uint32_t>(loop.arrays.size() + 1 - first),
        mTemps ? 1U : 0U, loop.start});
  // the values may be in another place than the target's
  bool lands = target and not temporary and
               (loop.arrays.size() > 1 or loop.arrays.front() != loop.target);
  if (packed or lands)
    emit(Op::END_ELEMENTS, {loop.target, ElementCells::cursor(loop.cells, 0)});
  patch(loop.exit);
  if (loop.unless != 0) {
    s::size_t end = emit_jump(Op::JUMP);
    patch(loop.unless);
    emit(Op::ELEMENTS, {3, loop.cells, loop.target, here() + 5});
    patch(end);
  }
  mTemps = loop.temps or temporary or lands;
  mUnit.args = loop.args;
  mElements.pop_back();
}

// In a loop: the value of what has one for all elements, or of an element of
// an array.
bool Compiler::visit_element(const ASTNode* node) {
  const Elements& loop = mElements.back();
  if (not loop.active) return false;
  if (auto it = loop.shared.find(node); it != loop.shared.end()) {
    const Operand& value = it->second;
    if (value.kind == OK::CONSTANT) {
      push_constant(value.value, value.type);
      mOperands.back().hollerith = value.hollerith;
      return true;
    }
    s::size_t code = mChunk.code.size();
    s::size_t depth = mDepth;
    if (value.type.type == TY::CHARACTER)
      emit(Op::LOAD_16, {value.value.text});
    else
      emit_load(Place{value.type, PK::FIXED, value.value.text, NO_REF});
    push_operand(value.type, code, depth);
    return true;
  }
  s::uint32_t index = element_array(node);
  auto cursor = loop.cursors.find(index);
  if (index == NO_ARRAY or cursor == loop.cursors.end()) return false;
  need_elements(node);
  const ArrayDesc& array = mChunk.arrays[index];
  load_element(cursor->second, array.type, array.ref);
  return true;
}

// The value of the element that the cursor is at.
void Compiler::load_element(
    s::uint32_t cursor,
    FunType type,
    s::uint32_t ref)
{
  s::size_t code = mChunk.code.size();
  s::size_t depth = mDepth;
  emit(Op::LOAD_8, {cursor});
  push_loaded(Place{type, PK::COMPUTED, 0, ref}, code, depth);
}

// The length of the temporary texts of the loop, if it is not constant.
void Compiler::set_text_length(const Elements& loop) {
  if (loop.target == NO_ARRAY) return;
  const ArrayDesc& target = mChunk.arrays[loop.target];
  if (not target.temporary or not target.type.varlen) return;
  emit_text_length(loop);
  emit(Op::SET_LENGTH, {target.ref});
}

// The length of the values of a CHARACTER expression, on the stack, when it
// is known at run time only: a sum for //, the longest for MAX and MIN.
void Compiler::emit_text_length(const Elements& loop) {
  struct Step {
    const ASTNode* node;      // nullptr: an operation on two lengths
    BOP op;                   // CAT, or another one for the longest
  };
  s::vector<Step> steps{Step{loop.values, BOP::CAT}};
  while (not steps.empty()) {
    auto [node, op] = steps.back();
    steps.pop_back();
    if (node == nullptr) {
      if (op != BOP::CAT) {
        finish_native(IF::MAX, 2, WIDE);
        continue;
      }
      pop_operand();
      Operand left = pop_operand();
      emit(Op::ADD_I);
      push_operand(WIDE, left.code, left.depth);
      continue;
    }
    FunType type = type_of(node);
    s::size_t code = mChunk.code.size();
    s::size_t depth = mDepth;
    if (auto it = loop.shared.find(node); it != loop.shared.end()) {
      if (it->second.kind == OK::CONSTANT)
        emit_value(it->second.value.length, Op::CONST_I);
      else
        emit(Op::LOAD_8, {it->second.value.text + 8});
    } else if (s::uint32_t array = product_array(node);
               array != NO_ARRAY and type.varlen) {
      emit(Op::LENGTH, {mChunk.arrays[array].ref});
    } else if (auto* var = dynamic_cast<const Var*>(node)) {
      emit_length(var->name, type);
    } else if (auto* cat = dynamic_cast<const BinaryOp*>(node)) {
      steps.push_back(Step{nullptr, BOP::CAT});
      steps.push_back(Step{cat->right, BOP::CAT});
      steps.push_back(Step{cat->left, BOP::CAT});
      continue;
    } else if (auto* unary = dynamic_cast<const UnaryOp*>(node)) {
      steps.push_back(Step{unary->expr, BOP::CAT});
      continue;
    } else if (auto* call = dynamic_cast<const Call*>(node);
               call != nullptr and type.varlen) {
      const s::vector<ASTNode*>& args = call->arguments;
      bool longest = same_name(call->name, "MAX") or
                     same_name(call->name, "MIN");
      for (s::size_t i = longest ? args.size() : 1; i-- > 1;) {
        steps.push_back(Step{nullptr, BOP::EQ});
        steps.push_back(Step{args[i], BOP::CAT});
      }
      steps.push_back(Step{args[0], BOP::CAT});
      continue;
    } else {
      emit_value(type.size, Op::CONST_I);
    }
    push_operand(WIDE, code, depth);
  }
  pop_operand();
}

// ------------------------------------------------------------------
// what uses the values
// ------------------------------------------------------------------

// An array whose shape and place ELEMENTS sets.
s::uint32_t Compiler::add_temporary(FunType type, s::size_t rank) {
  if (type.type == TY::CHARACTER and not type.varlen and
      type.size >= NO_LENGTH)
    check_type(type);
  constexpr s::string_view NAME = "an array expression";
  return add_array(ArrayDesc{
      .name = s::string(NAME),
      .dims = s::vector<ArrayDim>(rank, ArrayDim{1, 0, 0, 0}),
      .count = 0,
      .type = type,
      .base = 0,
      .extent = 0,
      .ref = add_ref(NAME),
      .adjustable = 0,
      .automatic = false,
      .assumed = false,
      .open = false,
      .temporary = true});
}

// The array that has the values of node converted to type: itself, or a
// temporary one that the task pushed here fills. The elements of a section
// are copied to follow each other if dense is set.
s::uint32_t Compiler::push_array(
    const ASTNode* node,
    FunType type,
    bool dense)
{
  node = without_parens(node);
  if (s::uint32_t array = element_array(node); array != NO_ARRAY) {
    FunType own = type_of(node);
    if (own.type == type.type and
        (own.type == TY::CHARACTER or own.size == type.size)) {
      need_elements(node);
      if (is_array(node)) return array_index(*node);
      if (is_section(node) and (dense or has_vectors(node)))
        return push_gathered(node);
      push_task(EK::PRODUCE, node);
      return array;
    }
  }
  s::uint32_t index = add_temporary(type, rank_of(node));
  push_task(EK::MAKE_ARRAY, node, type, index);
  return index;
}

// What a native takes of an array: where it is, how many elements it has
// and, of a CHARACTER one, how long they are; zeros for a mask that is not
// given.
void Compiler::array_data(s::uint32_t index) {
  if (index == NO_ARRAY) {
    emit_value(0, Op::CONST_I);
    return emit_value(0, Op::CONST_I);
  }
  emit(Op::ARRAY_DATA, {index});
  const ArrayDesc& array = mChunk.arrays[index];
  if (array.type.type != TY::CHARACTER) return;
  if (not array.type.varlen) return emit_value(array.type.size, Op::CONST_I);
  emit(Op::LENGTH, {array.temporary or array.section
                        ? array.ref : length_ref(array.name, array.type)});
}

// variable is an array or a section.
void Compiler::assign_array(const ASTNode* variable, const ASTNode* value) {
  bool section = is_section(variable);
  s::uint32_t target = section ? product_array(variable)
                               : array_index(*variable);
  FunType type = mChunk.arrays[target].type;
  check_type(type);
  if (section) check_vector_target(variable);
  const ASTNode* source = without_parens(value);
  if (s::uint32_t from = element_array(source);
      from != NO_ARRAY and same_values(type_of(source), type)) {
    if (is_array(source)) array_index(*source);
    Elements shapes{.values = source};
    conform(shapes, target);
    conform(shapes, from);
    s::size_t base = mTasks.size();
    push_vector_gather(source);
    if (section) push_section_place(variable);
    if (is_section(source)) push_section_place(source);
    else if (not is_array(source)) push_task(EK::PRODUCE, source);
    if (section) push_section(variable);
    if (is_section(source)) push_section(source);
    run_tasks(base);
    emit(Op::COPY, {target, from});
    return free_temps();
  }
  if (first_array(value) != NO_ARRAY) {
    Elements loop{.values = value};
    loop.type = type;
    loop.target = target;
    if (section) loop.section = variable;
    s::size_t base = mTasks.size();
    open_elements(s::move(loop));
    run_tasks(base);
    return free_temps();
  }
  s::size_t base = mTasks.size();
  if (section) push_section(variable);
  run_tasks(base);
  s::size_t args = mUnit.args;
  s::uint32_t cell = shared_cell();
  mUnit.args = args;
  compile_as(value, type);
  if (section) push_section_place(variable);
  run_tasks(base);
  if (type.type == TY::CHARACTER) {
    if (section and type.varlen)
      emit(Op::LENGTH, {mChunk.arrays[target].ref});
    else
      emit_length(mChunk.arrays[target].name, type);
    emit(Op::FIT_S);
    mTemps = true;
    emit(Op::STORE_16, {cell});
  } else {
    emit_store(Place{type, PK::FIXED, cell, NO_REF});
  }
  emit(Op::FILL, {target, cell});
  free_temps();
}

// DIM of a reduction whose result is a scalar; true if the code must check
// its value, the operand.
bool Compiler::check_dimension(
    const Call& node,
    const ASTNode* dim,
    s::size_t rank)
{
  s::string what = "DIM argument of " + s::string(node.name);
  require(dim, {TY::INTEGER}, what);
  if (first_array(dim) != NO_ARRAY) error(what + " must be a scalar");
  s::size_t code = mChunk.code.size();
  Operand value = compile_expr(dim);
  bool constant = value.kind == OK::CONSTANT;
  auto k = static_cast<long long>(value.value.integer);
  if (constant and (k < 1 or static_cast<unsigned long long>(k) > rank))
    error("the array argument of " + s::string(node.name) +
          " has no dimension " + s::to_string(k));
  if (constant) {
    truncate(code, value.depth);
    return false;
  }
  mOperands.push_back(value);
  convert_top(WIDE);
  return true;
}

void Compiler::finish_dimension() {
  finish_native(IF::DIMENSION, 1, FunType(TY::VOID));
  pop_operand();
}

// The argument i of node is not an array, or not valid at all.
void Compiler::no_array(const Call& node, s::size_t i) {
  compile_expr(node.arguments[i]);
  error("argument " + s::to_string(i + 1) + " of " + s::string(node.name) +
        " must be an array");
}

// The type of the values that the native of a reduction takes; checks the
// arguments but for DIM.
FunType Compiler::reduction_type(IF f, const Call& node) {
  const s::vector<ASTNode*>& args = node.arguments;
  s::string name(node.name);
  const ASTNode* back = array_argument(node, "BACK");
  if (rank_of(args[0]) == 0) no_array(node, 0);
  require(array_argument(node, "MASK"), {TY::LOGICAL},
          "MASK argument of " + name);
  require(back, {TY::LOGICAL}, "BACK argument of " + name);
  if (first_array(back) != NO_ARRAY)
    error("BACK argument of " + name + " must be a scalar");
  FunType type = type_of(args[0]);
  if (f != IF::FINDLOC) return type;
  FunType wanted = type_of(args[1]);
  if (type.type != wanted.type and
      not (is_numeric(type.type) and is_numeric(wanted.type)))
    error("arguments of " + name + " are " + type_text(type) + " and " +
          type_text(wanted));
  return FLAG;
}

// SUM, DOT_PRODUCT, MAXLOC, ... with a scalar for a value: the natives take
// whole arrays, the values of an expression or those that a mask selects from
// a temporary one.
void Compiler::visit_reduction(IF f, const Call& node, FunType result) {
  const s::vector<ASTNode*>& args = node.arguments;
  s::string name(node.name);
  const ASTNode* dim = array_argument(node, "DIM");
  const ASTNode* mask = array_argument(node, "MASK");
  const ASTNode* back = array_argument(node, "BACK");
  FunType type = reduction_type(f, node);
  s::size_t rank = rank_of(args[0]);
  push_operand(result, mChunk.code.size(), mDepth);
  if (dim != nullptr and check_dimension(node, dim, rank))
    finish_dimension();

  if (f == IF::DOT_PRODUCT) {
    FunType other = type_of(args[1]);
    if ((type.type == TY::LOGICAL) != (other.type == TY::LOGICAL))
      error("arguments of " + name + " are " + type_text(type) + " and " +
            type_text(other));
    if (rank_of(args[1]) == 0) no_array(node, 1);
    for (s::size_t i = 0; i < 2; ++i)
      if (rank_of(args[i]) != 1)
        error("argument " + s::to_string(i + 1) + " of " + name +
              " must be an array with one dimension");
    type = type.type == TY::LOGICAL ? FLAG4 : arith_type(type, other);
  }
  s::optional<s::uint32_t> native = find_native(f, type, result);
  if (not native)
    unsupported(quoted(node.name) + " of arrays of these types");

  // the shapes are compared here, the loops do so for one array each
  Elements shapes{.values = args[0]};
  s::vector<const ASTNode*> shared;
  add_operands(shapes, args[0], shared);
  if (mask != nullptr) add_operands(shapes, mask, shared);
  if (f == IF::DOT_PRODUCT) add_operands(shapes, args[1], shared);
  bool masked = mask != nullptr and first_array(mask) != NO_ARRAY;

  // the tasks run in the reverse order
  push_function(EK::REDUCE, f, result, *native);
  mTasks.back().node = &node;
  if (is_location(f)) push_argument(back, FLAG4);
  auto push_data = [this](s::uint32_t index) {
    push_task(EK::ARRAY_DATA, nullptr, FunType(TY::VOID), index);
  };
  if (f == IF::DOT_PRODUCT) {
    // both arrays are complete before the native has the address of one
    s::size_t slot = mTasks.size();
    push_data(0);
    push_data(0);
    mTasks[slot].count = push_array(args[1], type);
    mTasks[slot + 1].count = push_array(args[0], type);
    return;
  }
  bool locates = f == IF::MAXLOC or f == IF::MINLOC;
  s::size_t slot = mTasks.size();
  if (locates) push_data(NO_ARRAY);
  push_data(0);
  const ASTNode* values = without_parens(args[0]);
  if (locates and masked and names_array(values)) {
    // the native skips what the mask does not select
    mTasks[slot].count = push_array(mask, FLAG);
    mTasks[slot + 1].count = push_array(values, type);
    return;
  }
  if (mask == nullptr and f != IF::FINDLOC) {
    mTasks[slot + (locates ? 1 : 0)].count = push_array(args[0], type);
    return;
  }
  s::uint32_t index = add_temporary(type, rank);
  // before the values that it selects the mask gets its own array
  if (locates and masked) mTasks[slot].count = add_temporary(FLAG, rank);
  mTasks[slot + (locates ? 1 : 0)].count = index;
  push_function(EK::MAKE_ARRAY, f, type, index);
  mTasks.back().node = &node;
}

void Compiler::finish_reduction(const ExprTask& task) {
  if (is_location(task.function)) pop_operand();
  Operand start = pop_operand();
  const Native& native = natives()[task.count];
  emit(Op::NATIVE, {static_cast<s::uint32_t>(task.count)}, native.pops);
  push_slots(native.pushes);
  FunType given = native.result;
  if (given.type == TY::UNKNOWN) given = native.type;
  if (given.type == TY::CHARACTER) mTemps = true;
  push_operand(given, start.code, start.depth);
  convert_top(task.type);
}

} // namespace f77i
