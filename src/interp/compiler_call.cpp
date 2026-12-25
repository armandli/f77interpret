#include <compiler.h>

#include <cassert>

#include <algorithm>
#include <bit>
#include <utility>

#include <typing.h>

// Program units, calls, actual arguments and statement functions (ADR-048).

namespace f77i {

// ------------------------------------------------------------------
// units
// ------------------------------------------------------------------

void Compiler::collect_units(const TransUnit& file) {
  for (const ASTNode* unit : file.units) {
    Source source{unit, nullptr, nullptr, nullptr, nullptr, {}, false, 0};
    if (auto* sub = dynamic_cast<const Sub*>(unit)) {
      source.name = sub->name;
      source.body = &sub->body;
      source.symbols = &sub->symbols;
      source.parameters = &sub->parameters;
    } else if (auto* f = dynamic_cast<const Function*>(unit)) {
      source.name = f->name;
      source.body = &f->body;
      source.symbols = &f->symbols;
      source.parameters = &f->parameters;
      source.function = f;
    } else if (auto* data = dynamic_cast<const BlockData*>(unit)) {
      source.name = data->name;
      source.body = &data->body;
      source.symbols = &data->symbols;
    } else {
      auto* prog = static_cast<const Prog*>(unit);
      source.body = &prog->body;
      source.symbols = &prog->symbols;
    }
    source.commons = s::any_of(
        source.body->stmts.begin(), source.body->stmts.end(),
        [](const ASTNode* node) {
          return dynamic_cast<const Common*>(node) != nullptr;
        });
    mFile.push_back(source);
    if (source.parameters != nullptr)
      mProcedures.try_emplace(SymbolTable::key(source.name), source,
                              s::nullopt);
  }
}

// Begins with a unit: declarations and COMMON are looked at when needed.
void Compiler::open_unit(const Source& source) {
  mUnit = UnitState{};
  mUnit.source = source;
  mUnit.symbols = source.symbols;
  mLine = source.node->line;
}

s::uint32_t Compiler::add_unit(const Source& source) {
  UnitDesc unit{{}, FunType(TY::VOID), 0,
                static_cast<s::uint32_t>(mChunk.refs.size()), 0, 0};
  if (auto* sub = dynamic_cast<const Sub*>(source.node)) {
    unit.name = SymbolTable::key(sub->name);
  } else if (source.function != nullptr) {
    unit.name = SymbolTable::key(source.function->name);
    unit.result = source.function->return_type;
    check_type(unit.result);
    if (unit.result.type == TY::CHARACTER) {
      add_ref(unit.name);
    } else {
      s::string prefix = s::exchange(mUnitPrefix, unit.name + ".");
      unit.cell = allocate(unit.name, unit.result, unit.result.size);
      mUnitPrefix = s::move(prefix);
    }
  }
  if (source.parameters != nullptr)
    for (s::string_view name : *source.parameters) {
      if (name == "*")
        unsupported("the alternate return dummy '*' of " + quoted(unit.name));
      add_ref(name);
    }
  unit.params = static_cast<s::uint32_t>(mChunk.refs.size()) - unit.refs;
  mChunk.units.push_back(s::move(unit));
  mSources.push_back(source);
  return static_cast<s::uint32_t>(mChunk.units.size() - 1);
}

// The unit the procedure name is, which is then compiled.
s::uint32_t Compiler::unit_index(s::string_view name) {
  auto it = mProcedures.find(SymbolTable::key(name));
  if (it != mProcedures.end()) {
    auto& [source, index] = it->second;
    if (not index) index = add_unit(source);
    return *index;
  }
  for (const auto& [key, procedure] : mProcedures)
    for (const ASTNode* node : procedure.first.body->stmts)
      if (auto* entry = dynamic_cast<const Entry*>(node);
          entry != nullptr and same_name(entry->name, name))
        unsupported("a reference to the ENTRY " + quoted(name));
  error("the procedure " + quoted(name) + " is not defined in the file");
}

void Compiler::compile_unit(s::size_t index) {
  open_unit(mSources[index]);
  mUnit.index = index;
  mUnit.runs = true;
  const UnitDesc unit = mChunk.units[index];
  if (index > 0) mUnitPrefix = unit.name + ".";
  s::uint32_t ref = unit.refs;
  if (unit.result.type == TY::CHARACTER) mUnit.refs.emplace(unit.name, ref++);
  if (mUnit.source.parameters != nullptr)
    for (s::string_view name : *mUnit.source.parameters)
      mUnit.refs.emplace(SymbolTable::key(name), ref++);
  read_declarations(*mUnit.source.body);
  mMaxDepth = 0;
  s::uint32_t start = here();
  mOpenBlocks.push_back(open_block());
  compile_body(mUnit.source.body->stmts);
  emit(index == 0 ? Op::HALT : Op::RETURN);
  close_block(mOpenBlocks.back());
  mOpenBlocks.pop_back();
  resolve_labels();
  resolve_formats();
  compile_functions();
  mChunk.units[index].entry = compile_entry(start);
  // the slots of a unit are above those of the units that wait for it
  mChunk.stack_size += mMaxDepth;
  assert(mDepth == 0 and mOperands.empty() and mLoops.empty());
  initialize_unit();
}

// ------------------------------------------------------------------
// what is done on entry to a unit
// ------------------------------------------------------------------

void Compiler::read_declarations(const CmpStmt& body) {
  auto declare = [this](s::string_view name, const ASTNode* length, int line) {
    Declaration& d = mUnit.declarations.try_emplace(
        SymbolTable::key(name), nullptr, line).first->second;
    if (length != nullptr) d = Declaration{length, line};
  };
  if (const Function* f = mUnit.source.function;
      f != nullptr and f->length != nullptr)
    declare(f->name, f->length, f->line);
  for (const ASTNode* node : body.stmts) {
    if (auto* decl = dynamic_cast<const Decl*>(node)) {
      if (decl->sizes != nullptr or decl->length != nullptr)
        declare(decl->name, decl->length, decl->line);
    } else if (auto* dim = dynamic_cast<const Dimension*>(node)) {
      declare(dim->variable, nullptr, dim->line);
    } else if (auto* function = dynamic_cast<const StmtFunc*>(node)) {
      mUnit.functions.try_emplace(SymbolTable::key(function->name), function,
                                  s::vector<Cell>{}, NO_REF);
    } else if (auto* implicit = dynamic_cast<const Implicit*>(node)) {
      s::size_t length = 0;
      for (const ImplicitSpec& spec : implicit->specs) {
        if (not spec.type.varlen or length == implicit->lengths.size())
          continue;
        const ASTNode* expr = implicit->lengths[length++];
        s::string letters = SymbolTable::key(s::string{spec.first, spec.last});
        for (char c = letters[0]; c <= letters[1]; ++c)
          mUnit.implicit_lengths[static_cast<s::size_t>(c - 'A')] = expr;
      }
    }
  }
}

// name is a key
Compiler::Declaration Compiler::declaration(s::string_view name) const {
  auto it = mUnit.declarations.find(name);
  Declaration out = it != mUnit.declarations.end()
      ? it->second : Declaration{nullptr, mUnit.source.node->line};
  auto sym = mUnit.symbols->find(name);
  if (out.length == nullptr and not (sym and sym->get().typed))
    out.length =
        mUnit.implicit_lengths[static_cast<s::size_t>(name.front() - 'A')];
  return out;
}

// The ref that has the length of the CHARACTER name, a key, on entry to the
// unit: a dummy's or a new one.
s::uint32_t Compiler::length_ref(s::string_view name, FunType type) {
  if (auto it = mUnit.length_refs.find(name); it != mUnit.length_refs.end())
    return it->second;
  auto dummy = mUnit.refs.find(name);
  bool assumed = type.varlen and declaration(name).length == nullptr;
  if (assumed and dummy == mUnit.refs.end())
    unsupported("the length of " + quoted(name));
  s::uint32_t ref = dummy != mUnit.refs.end() ? dummy->second : add_ref(name);
  mUnit.length_refs.emplace(name, ref);
  if (not assumed) add_step(EN::LENGTH, name, type, ref);
  return ref;
}

void Compiler::add_step(
    EN kind,
    s::string_view name,
    FunType type,
    s::uint32_t index)
{
  auto [last, fresh] = mUnit.last_steps.try_emplace(s::string(name),
                                                    EntryStep::NONE);
  Declaration declared = declaration(name);
  mUnit.steps.push_back(EntryStep{
      last->first, type.varlen ? declared.length : nullptr, type,
      last->second, index, declared.line, kind});
  last->second = mUnit.steps.size() - 1;
}

// The code on entry stands after the unit's body, which tells what is
// needed. Returns where the unit starts.
s::uint32_t Compiler::compile_entry(s::uint32_t body) {
  if (mUnit.steps.empty()) return body;
  s::uint32_t entry = here();
  s::size_t functions = mUnit.used_functions.size();
  for (s::size_t i = 0; i < mUnit.steps.size(); ++i)
    order_step(i);
  if (mUnit.used_functions.size() > functions)
    unsupported("a statement function in a specification expression");
  mChunk.code[emit_jump(Op::JUMP)] = body;
  return entry;
}

// Compiles a step after those it depends on.
void Compiler::order_step(s::size_t index) {
  s::vector<s::size_t> waiting{index};
  while (not waiting.empty()) {
    s::size_t at = waiting.back();
    if (not mUnit.steps[at].open) {
      mUnit.steps[at].open = true;
      push_step_names(EntryStep(mUnit.steps[at]), waiting);
      continue;
    }
    waiting.pop_back();
    if (mUnit.steps[at].done) continue;
    mUnit.steps[at].done = true;
    compile_step(EntryStep(mUnit.steps[at]));
  }
}

void Compiler::push_step_names(
    const EntryStep& step,
    s::vector<s::size_t>& out)
{
  if (step.after != EntryStep::NONE) out.push_back(step.after);
  s::vector<const ASTNode*> nodes{step.kind == EN::LENGTH ? step.length
                                                          : nullptr};
  if (step.kind == EN::ARRAY)
    for (const ASTNode* node : *mUnit.symbols->find(step.name)->get().dims) {
      auto* bound = static_cast<const Bound*>(node);
      nodes.push_back(bound->lower);
      nodes.push_back(bound->upper);
    }
  mLine = step.line;
  while (not nodes.empty()) {
    const ASTNode* node = nodes.back();
    nodes.pop_back();
    s::vector<const ASTNode*> parts = operands(node);
    nodes.insert(nodes.end(), parts.begin(), parts.end());
    if (auto* element = dynamic_cast<const Indexing*>(node))
      node = element->variable;
    auto* var = dynamic_cast<const Var*>(node);
    if (var == nullptr) continue;
    auto sym = mUnit.symbols->find(var->name);
    if (sym and sym->get().is_param()) continue;
    cell(var->name, var->rtype);
    auto it = mUnit.last_steps.find(SymbolTable::key(var->name));
    if (it == mUnit.last_steps.end()) continue;
    const EntryStep& needed = mUnit.steps[it->second];
    if (needed.open and not needed.done)
      error("the declaration of " + quoted(step.name) + " depends on itself");
    out.push_back(it->second);
  }
}

void Compiler::compile_step(const EntryStep& step) {
  mLine = step.line;
  FunType wide(TY::INTEGER, 8);
  switch (step.kind) {
  case EN::LENGTH:
    require(step.length, {TY::INTEGER}, "a CHARACTER length");
    if (step.length != nullptr) compile_as(step.length, wide);
    else emit_value(step.type.size, Op::CONST_I);
    emit(Op::SET_LENGTH, {step.index});

  break; case EN::ARRAY: {
    s::uint32_t adjustable = mChunk.arrays[step.index].adjustable;
    const auto& dims = *mUnit.symbols->find(step.name)->get().dims;
    for (s::size_t i = 0; i < dims.size(); ++i) {
      if ((adjustable >> i & 1) == 0) continue;
      auto* bound = static_cast<const Bound*>(dims[i]);
      require(bound->lower, {TY::INTEGER}, "an array bound");
      if (bound->lower != nullptr) compile_as(bound->lower, wide);
      else emit_value(1, Op::CONST_I);
      // that of A(N:*) is not looked at
      if (dynamic_cast<const Star*>(bound->upper) == nullptr) {
        require(bound->upper, {TY::INTEGER}, "an array bound");
        compile_as(bound->upper, wide);
      } else {
        emit_value(1, Op::CONST_I);
      }
    }
    if (adjustable != 0)
      emit(Op::SHAPE, {step.index}, 2 * s::popcount(adjustable));
    else
      emit(Op::BIND, {step.index});
  }

  break; default:
    emit(Op::ALLOCATE, {step.index});
  }
  free_temps();
}

// ------------------------------------------------------------------
// statement functions
// ------------------------------------------------------------------

s::optional<s::reference_wrapper<Compiler::StmtFunction>>
Compiler::stmt_function(s::string_view name) {
  if (mUnit.functions.empty()) return s::nullopt;
  auto it = mUnit.functions.find(SymbolTable::key(name));
  if (it == mUnit.functions.end()) return s::nullopt;
  return it->second;
}

// Each is a subroutine of its own, compiled once, so that one that refers
// twice to another, that twice to a third and so on stays small.
void Compiler::compile_functions() {
  s::uint32_t first = static_cast<s::uint32_t>(mChunk.functions.size() -
                                               mUnit.used_functions.size());
  s::size_t depth = mMaxDepth;
  // a body may refer to more of them
  for (s::size_t i = 0; i < mUnit.used_functions.size(); ++i) {
    mFunction = mUnit.used_functions[i];
    const StmtFunc& node = *mFunction->node;
    mFunctionCells = {};
    for (s::size_t p = 0; p < node.parameters.size(); ++p)
      mFunctionCells.emplace(SymbolTable::key(node.parameters[p]),
                             mFunction->params[p]);
    // it may run while an argument list of the unit waits
    mUnit.arg_cells.clear();
    mLine = node.line;
    mMaxDepth = 0;
    mChunk.functions[mFunction->index].entry = here();
    if (node.rtype.type == TY::CHARACTER) {
      compile_as(node.expr, node.rtype);
      emit_length(node.name, node.rtype);
      emit(Op::FIT_S);
    } else {
      compile_as(node.expr, node.rtype);
    }
    emit(Op::RETURN_FUNC, {mFunction->index});
    mDepth = 0;
    mTemps = false;
    mChunk.stack_size += mMaxDepth;
  }
  mFunction = nullptr;
  mFunctionCells = {};
  mUnit.arg_cells.clear();
  mMaxDepth = depth;
  check_recursion(first);
}

// Statement functions that refer to each other in a circle would never
// return: removes those that no other one refers to until none is left.
void Compiler::check_recursion(s::uint32_t first) {
  s::size_t count = mUnit.used_functions.size();
  s::vector<s::vector<s::size_t>> callees(count);
  s::vector<s::size_t> callers(count);
  for (auto [from, to] : mUnit.references) {
    callees[from - first].push_back(to - first);
    ++callers[to - first];
  }
  s::vector<s::size_t> free;
  for (s::size_t i = 0; i < count; ++i)
    if (callers[i] == 0) free.push_back(i);
  while (not free.empty()) {
    s::size_t i = free.back();
    free.pop_back();
    for (s::size_t to : callees[i])
      if (--callers[to] == 0) free.push_back(to);
  }
  for (s::size_t i = 0; i < count; ++i) {
    if (callers[i] == 0) continue;
    mLine = mUnit.used_functions[i]->node->line;
    error("the statement function " +
          quoted(mUnit.used_functions[i]->node->name) + " refers to itself");
  }
}

void Compiler::visit_function(const Call& node, StmtFunction& function) {
  const StmtFunc& definition = *function.node;
  if (function.index == NO_REF) {
    check_type(definition.rtype);
    for (s::string_view name : definition.parameters) {
      FunType type = mUnit.symbols->type_of(name);
      check_type(type);
      Cell cell{type, 0, static_cast<s::uint32_t>(type.size), SCALAR,
                NO_REF};
      if (type.type == TY::CHARACTER)
        cell.ref = add_ref(name);
      else
        cell.offset = allocate(SymbolTable::key(definition.name) + "." +
                               SymbolTable::key(name), type, type.size);
      function.params.push_back(cell);
    }
    function.index = static_cast<s::uint32_t>(mChunk.functions.size());
    mChunk.functions.push_back(
        FunctionDesc{SymbolTable::key(definition.name), 0});
    mUnit.used_functions.push_back(&function);
  }
  if (node.arguments.size() != function.params.size())
    error("the statement function " + quoted(node.name) + " has " +
          s::to_string(function.params.size()) + " arguments");
  push_operand(definition.rtype, mChunk.code.size(), mDepth);
  push_task(EK::CALL_FUNCTION, &node);
  for (s::size_t i = node.arguments.size(); i-- > 0;) {
    check_dummy(node, i, function.params[i].type);
    push_visit_as(node.arguments[i], function.params[i].type);
  }
}

// All arguments are on the stack, so a reference within them to the same
// function has ended when its dummies are set.
void Compiler::finish_function(const Call& node) {
  StmtFunction& function = *stmt_function(node.name);
  for (s::size_t i = function.params.size(); i-- > 0;) {
    const Cell& cell = function.params[i];
    pop_operand();
    if (cell.ref == NO_REF) {
      emit_store(place(cell));
    } else {
      emit_length(function.node->parameters[i], cell.type);
      emit(Op::FIT_S);
      emit(Op::SET_TEXT, {cell.ref});
    }
  }
  emit(Op::CALL_FUNC, {function.index});
  if (mFunction != nullptr)
    mUnit.references.emplace_back(mFunction->index, function.index);
  mCallEnd = mChunk.code.size();
  mTemps = true;
  FunType type = function.node->rtype;
  bool text = type.type == TY::CHARACTER;
  push_slots(text or type.size == 16 ? 2 : 1);
  Operand start = pop_operand();
  push_operand(text ? FunType(TY::CHARACTER, VT::VARLEN) : type, start.code,
               start.depth);
}

// ------------------------------------------------------------------
// calls
// ------------------------------------------------------------------

Compiler::Callee Compiler::callee(const Call& node) {
  s::string name = SymbolTable::key(node.name);
  if (auto it = mUnit.refs.find(name); it != mUnit.refs.end())
    return Callee{true, it->second};
  auto sym = mUnit.symbols->find(name);
  bool external = sym and sym->get().external;
  if (sym and sym->get().overloaded)
    unsupported("a reference to the generic name " + quoted(node.name));
  if (node.rtype.type == TY::VOID) {
    if (not external and is_gnu_intrinsic_subroutine(name))
      unsupported("the intrinsic subroutine " + quoted(node.name));
  }
  s::uint32_t index = unit_index(name);
  FunType result = mChunk.units[index].result;
  if (result.type != node.rtype.type or
      (result.type != TY::CHARACTER and result.size != node.rtype.size))
    error(quoted(node.name) + " is referenced as " +
          type_text(node.rtype) + " but defined as " + type_text(result));
  return Callee{false, index};
}

// The operand pushed first holds where the code of the reference starts and
// the cells for arguments that were in use before it.
void Compiler::visit_call(const Call& node) {
  if (auto function = stmt_function(node.name))
    return visit_function(node, *function);
  if (auto info = intrinsic(node.name); info and node.rtype.type != TY::VOID)
    return visit_intrinsic(node, *info);
  callee(node);
  push_operand(node.rtype, mChunk.code.size(), mDepth);
  mOperands.back().value.integer = mUnit.args;
  if (node.rtype.type == TY::CHARACTER) {
    emit_length(node.name, node.rtype);
    emit(Op::RESULT_S);
    mTemps = true;
  }
  push_task(EK::CALL, &node);
  for (s::size_t i = node.arguments.size(); i-- > 0;)
    push_task(EK::ARGUMENT, node.arguments[i]);
}

void Compiler::finish_call(const Call& node) {
  Operand start = pop_operand();
  mUnit.args = static_cast<s::size_t>(start.value.integer);
  Callee callee = this->callee(node);
  FunType type = node.rtype;
  bool text = type.type == TY::CHARACTER;
  s::size_t count = node.arguments.size() + (text ? 1 : 0);
  if (count > INT32_MAX / 2) error("too many arguments");
  auto refs = static_cast<s::uint32_t>(count);
  int pops = 2 * static_cast<int>(count);
  if (callee.dummy)
    emit(Op::CALL_REF,
         {callee.index, refs, static_cast<s::uint32_t>(type.type),
          text ? 0 : static_cast<s::uint32_t>(type.size)}, pops);
  else
    emit(Op::CALL, {callee.index, refs}, pops);
  mCallEnd = mChunk.code.size();
  if (text or type.type == TY::VOID)
    return push_operand(text ? FunType(TY::CHARACTER, VT::VARLEN) : type,
                        start.code, start.depth);
  Place result{type, PK::COMPUTED, 0, NO_REF};
  if (callee.dummy)
    emit(Op::RESULT_X);
  else
    result = Place{type, PK::FIXED, mChunk.units[callee.index].cell, NO_REF};
  push_loaded(result, start.code, start.depth);
}

// ------------------------------------------------------------------
// actual arguments: each leaves a Ref on the stack
// ------------------------------------------------------------------

void Compiler::argument(const ASTNode* node) {
  if (auto* n = dynamic_cast<const Var*>(node)) return variable_argument(*n);
  if (auto* n = dynamic_cast<const Indexing*>(node)) {
    push_task(EK::ARG_ELEMENT, n);
    return push_subscripts(*n);
  }
  auto* sub = dynamic_cast<const Substring*>(node);
  if (sub != nullptr and is_variable_node(sub)) {
    push_task(EK::ARG_SUBSTR, sub);
    push_bounds(*sub);
    return push_task(EK::ARGUMENT, sub->target);
  }
  if (dynamic_cast<const AltReturn*>(node) != nullptr)
    unsupported("an alternate return argument");
  if (auto* n = dynamic_cast<const UnaryOp*>(node);
      n != nullptr and n->op == UOP::PAREN and is_array(n->expr)) {
    auto& var = static_cast<const Var&>(*n->expr);
    if (mUnit.refs.contains(SymbolTable::key(var.name))) {
      variable_argument(var);
    } else {
      Cell copied = cell(var.name, var.rtype);
      // not what follows the array in COMMON
      if (copied.ref == NO_REF)
        copied.extent = static_cast<s::uint32_t>(
            mChunk.arrays[copied.array].count * copied.type.size);
      cell_argument(copied);
    }
    mTemps = true;
    return emit(Op::ARG_COPY);
  }
  push_task(EK::ARG_VALUE, node);
  push_task(EK::VISIT, node);
}

void Compiler::variable_argument(const Var& node) {
  if (is_function_dummy(node.name)) return cell_argument(cell(node.name,
                                                              node.rtype));
  s::string name = SymbolTable::key(node.name);
  auto sym = mUnit.symbols->find(name);
  if (sym and sym->get().is_param()) {
    push_task(EK::ARG_VALUE, &node);
    return push_task(EK::VISIT, &node);
  }
  if (auto ref = mUnit.refs.find(name); ref != mUnit.refs.end()) {
    // a dummy's bounds do not matter, and it may be a procedure
    if (node.rtype.type == TY::CHARACTER) length_ref(name, node.rtype);
    return emit(Op::ARG_REF, {ref->second});
  }
  if (sym and (sym->get().intrinsic or sym->get().func_ref))
    if (auto info = intrinsic(name)) {
      if (not intrinsic_function(name))
        unsupported("the intrinsic function " + quoted(name));
      emit_value(NO_LENGTH, Op::CONST_I);
      return emit(Op::ARG_UNIT, {intrinsic_unit(name, *info)});
    }
  bool self = mUnit.source.function == nullptr and
              name == mChunk.units[mUnit.index].name;
  if (self or (sym and sym->get().is_procedure())) {
    s::uint32_t unit = unit_index(name);
    if (node.rtype.type == TY::CHARACTER and
        mChunk.units[unit].result.type == TY::CHARACTER)
      emit_length(name, node.rtype);
    else
      emit_value(NO_LENGTH, Op::CONST_I);
    return emit(Op::ARG_UNIT, {unit});
  }
  cell_argument(cell(name, node.rtype));
}

void Compiler::cell_argument(const Cell& cell) {
  if (cell.ref != NO_REF) return emit(Op::ARG_REF, {cell.ref});
  emit(Op::ARG_CELL, {cell.offset, cell.extent,
                      cell.type.type == TY::CHARACTER
                          ? static_cast<s::uint32_t>(cell.type.size)
                          : cell.extent});
}

// The element and those after it.
void Compiler::element_argument(const Indexing& node) {
  Place place = element_place(node);
  s::uint32_t index = cell(node.variable->name, node.variable->rtype).array;
  if (place.kind == PK::COMPUTED) return emit(Op::ARG_ELEM, {index});
  const ArrayDesc& array = mChunk.arrays[index];
  auto bytes = static_cast<s::uint32_t>(
      array.base + array.extent - place.offset);
  emit(Op::ARG_CELL,
       {place.offset, bytes, array.type.type == TY::CHARACTER
                                 ? static_cast<s::uint32_t>(array.type.size)
                                 : bytes});
}

void Compiler::substring_argument(const Substring& node) {
  s::uint32_t given = pop_bounds(node);
  emit(Op::ARG_SUBSTR, {given, substring_name(node)},
       2 + s::popcount(given));
}

// The value of an expression, a new copy at each evaluation: the procedure
// may change it, also when it is a constant.
void Compiler::value_argument() {
  Operand value = pop_operand();
  check_type(value.type);
  if (value.type.type == TY::CHARACTER) {
    if (value.hollerith) pad_hollerith(value);
    mTemps = true;
    return emit(Op::ARG_TEXT);
  }
  if (mUnit.args == mUnit.arg_cells.size())
    mUnit.arg_cells.push_back(
        allocate("argument", FunType(TY::COMPLEX, 16), 16));
  s::uint32_t offset = mUnit.arg_cells[mUnit.args++];
  auto size = static_cast<s::uint32_t>(value.type.size);
  emit_store(Place{value.type, PK::FIXED, offset, NO_REF});
  emit(Op::ARG_CELL, {offset, size, size});
}

} // namespace f77i
