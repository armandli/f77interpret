#include <compiler.h>

#include <cassert>

#include <algorithm>
#include <bit>
#include <utility>

#include <typing.h>

// Program units, calls, actual arguments and statement functions (ADR-048).

namespace f77i {

namespace {

// a *label argument
bool is_alternate(const ASTNode* argument) {
  return dynamic_cast<const AltReturn*>(argument) != nullptr;
}

} // namespace

// ------------------------------------------------------------------
// units
// ------------------------------------------------------------------

Compiler::Source Compiler::unit_source(const ASTNode* unit) {
  Source source{};
  source.node = unit;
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
  auto has_star = [](const s::vector<s::string_view>& names) {
    return s::ranges::find(names, "*") != names.end();
  };
  source.alternates = source.parameters != nullptr and
                      has_star(*source.parameters);
  for (const ASTNode* node : source.body->stmts) {
    if (dynamic_cast<const Common*>(node) != nullptr) source.commons = true;
    auto* entry = dynamic_cast<const Entry*>(node);
    if (entry == nullptr) continue;
    source.entries.push_back(entry);
    source.alternates = source.alternates or has_star(entry->parameters);
    if (source.function == nullptr) continue;
    for (FunType type : {source.function->return_type, entry->rtype})
      if (type.type == TY::CHARACTER and not type.varlen)
        mEntryRoom = s::max(mEntryRoom,
                            static_cast<s::uint32_t>(type.size));
  }
  return source;
}

void Compiler::collect_units(const TransUnit& file) {
  for (const ASTNode* unit : file.units) {
    Source source = unit_source(unit);
    if (source.parameters != nullptr) {
      mProcedures.try_emplace(SymbolTable::key(source.name), mFile.size(), 0,
                              NO_CELLS);
      for (s::size_t i = 0; i < source.entries.size(); ++i)
        mProcedures.try_emplace(SymbolTable::key(source.entries[i]->name),
                                mFile.size(), i + 1, NO_CELLS);
    }
    mFile.push_back(s::move(source));
  }
}

// Begins with a unit: declarations and COMMON are looked at when needed.
void Compiler::open_unit(const Source& source) {
  mUnit = UnitState{};
  mUnit.source = source;
  mUnit.symbols = source.symbols;
  mLine = source.node->line;
}

// The unit and after it its ENTRYs, each a unit of the chunk of its own but
// for the storage: where one is called, all are active (ADR-055).
s::uint32_t Compiler::add_unit(const Source& source) {
  bool function = source.function != nullptr;
  s::uint32_t index = add_entry(
      source, function ? source.function->return_type : FunType(TY::VOID));
  Source part = source;
  part.entries.clear();
  part.entry = true;
  for (const Entry* entry : source.entries) {
    part.name = entry->name;
    part.parameters = &entry->parameters;
    s::uint32_t added = add_entry(part, entry->rtype);
    mChunk.units[added].owner = index;
  }
  if (not function) return index;
  // the results are one variable, whatever their types (gfortran)
  s::span<UnitDesc> units(mChunk.units.begin() + index, mChunk.units.end());
  s::size_t size = 0;
  for (const UnitDesc& unit : units)
    if (not unit.result.varlen) size = s::max(size, unit.result.size);
  if (units.front().result.type == TY::CHARACTER) {
    for (s::size_t i = index; units.size() > 1 and i < mSources.size(); ++i)
      mSources[i].room = static_cast<s::uint32_t>(size);
    return index;
  }
  s::string prefix = s::exchange(mUnitPrefix, units.front().name + ".");
  s::uint32_t cell = allocate(
      units.front().name,
      units.size() > 1 ? FunType(TY::UNKNOWN) : units.front().result, size);
  mUnitPrefix = s::move(prefix);
  for (UnitDesc& unit : units)
    unit.cell = cell;
  return index;
}

s::uint32_t Compiler::add_entry(const Source& source, FunType result) {
  auto index = static_cast<s::uint32_t>(mChunk.units.size());
  auto refs = static_cast<s::uint32_t>(mChunk.refs.size());
  UnitDesc unit{SymbolTable::key(source.name), result, 0, refs, 0, 0, index,
                refs, 0, 0, 0, 0};
  if (dynamic_cast<const Prog*>(source.node) != nullptr) unit.name.clear();
  if (result.type != TY::VOID) check_type(result);
  if (result.type == TY::CHARACTER) {
    add_ref(unit.name);
    unit.results = 1;
  }
  if (source.parameters != nullptr)
    for (s::string_view name : *source.parameters)
      if (name != "*") add_ref(name);
  unit.params = static_cast<s::uint32_t>(mChunk.refs.size()) - refs;
  mChunk.units.push_back(s::move(unit));
  mSources.push_back(source);
  if (mSession != nullptr) mSession->callees.resize(mSources.size());
  return index;
}

// The unit or ENTRY the procedure name is, which is then compiled.
s::uint32_t Compiler::unit_index(s::string_view name) {
  auto it = mProcedures.find(SymbolTable::key(name));
  if (it == mProcedures.end())
    error("the procedure " + quoted(name) + " is not defined" +
          (mSession != nullptr ? " yet" : " in the file"));
  Procedure& procedure = it->second;
  if (procedure.unit == NO_CELLS) {
    const Source& source = mFile[procedure.source];
    Procedure& unit = mProcedures.find(SymbolTable::key(source.name))->second;
    if (unit.unit == NO_CELLS) unit.unit = add_unit(source);
    procedure.unit = unit.unit + static_cast<s::uint32_t>(procedure.entry);
  }
  note_callee(procedure.unit);
  return procedure.unit;
}

void Compiler::compile_unit(s::size_t index) {
  open_unit(mSources[index]);
  mUnit.index = index;
  mUnit.runs = true;
  auto arrays = static_cast<s::uint32_t>(mChunk.arrays.size());
  const UnitDesc unit = mChunk.units[index];
  if (index > 0) mUnitPrefix = unit.name + ".";
  bool entries = not mUnit.source.entries.empty();
  if (mUnit.source.function != nullptr) {
    mUnit.results.insert(unit.name);
    for (const Entry* entry : mUnit.source.entries)
      mUnit.results.insert(SymbolTable::key(entry->name));
  }
  if (entries) {
    add_dummies(index);
  } else {
    s::uint32_t ref = unit.refs;
    if (unit.result.type == TY::CHARACTER) mUnit.refs.emplace(unit.name, ref++);
    if (mUnit.source.parameters != nullptr)
      for (s::string_view name : *mUnit.source.parameters)
        if (name != "*") mUnit.refs.emplace(SymbolTable::key(name), ref++);
  }
  read_declarations(*mUnit.source.body);
  mMaxDepth = 0;
  s::uint32_t start = here();
  mUnit.starts.push_back(start);
  mOpenBlocks.push_back(open_block());
  compile_body(mUnit.source.body->stmts);
  emit_poll();
  return_statement(nullptr);
  close_block(mOpenBlocks.back());
  mOpenBlocks.pop_back();
  resolve_labels();
  resolve_formats();
  compile_functions();
  if (entries) compile_entries(index);
  else mChunk.units[index].entry = compile_entry(start);
  mChunk.units[index].arrays = arrays;
  mChunk.units[index].array_count =
      static_cast<s::uint32_t>(mChunk.arrays.size()) - arrays;
  // the slots of a unit are above those of the units that wait for it
  mChunk.stack_size += mMaxDepth;
  assert(mDepth == 0 and mOperands.empty() and mLoops.empty());
  initialize_unit();
}

// The refs the body of a unit with ENTRYs uses, whichever of them is called:
// of the names of CHARACTER results, each of which has its own length, and of
// the dummies of all lists. A call sets those of its list.
void Compiler::add_dummies(s::size_t index) {
  auto first = static_cast<s::uint32_t>(mChunk.refs.size());
  auto count = [&] {
    return static_cast<s::uint32_t>(mChunk.refs.size()) - first;
  };
  s::size_t end = index + 1 + mUnit.source.entries.size();
  UnitDesc& unit = mChunk.units[index];
  if (unit.result.type == TY::CHARACTER)
    for (s::size_t i = index; i < end; ++i)
      mUnit.refs.emplace(mChunk.units[i].name, add_ref(mChunk.units[i].name));
  unit.results = count();
  for (s::size_t i = index; i < end; ++i)
    for (s::string_view name : *mSources[i].parameters)
      if (name != "*" and not mUnit.refs.contains(SymbolTable::key(name)))
        mUnit.refs.emplace(SymbolTable::key(name), add_ref(name));
  unit.dummies = first;
  unit.dummy_count = count();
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
  compile_steps();
  mChunk.code[emit_jump(Op::JUMP)] = body;
  return entry;
}

// The same for a unit with ENTRYs: at each the refs of the body take the
// arguments of its list, all others stand for nothing.
void Compiler::compile_entries(s::size_t index) {
  const s::uint32_t first = mChunk.units[index].dummies;
  const s::uint32_t results = mChunk.units[index].results;
  for (s::size_t i = 0; i < mUnit.starts.size(); ++i) {
    mLine = i == 0 ? mUnit.source.node->line
                   : mUnit.source.entries[i - 1]->line;
    s::uint32_t entry = here();
    emit(Op::CLEAR, {static_cast<s::uint32_t>(index)});
    s::uint32_t ref = mChunk.units[index + i].refs;
    mUnit.given.clear();
    if (results != 0) emit(Op::COPY_REF, {ref++, first, results});
    for (s::string_view name : *mSources[index + i].parameters) {
      if (name == "*") continue;
      s::uint32_t to = mUnit.refs.find(SymbolTable::key(name))->second;
      emit(Op::COPY_REF, {ref++, to, 1});
      mUnit.given.insert(to);
    }
    for (EntryStep& step : mUnit.steps)
      step.open = step.done = step.skipped = false;
    compile_steps();
    mChunk.code[emit_jump(Op::JUMP)] = mUnit.starts[i];
    mChunk.units[index + i].entry = entry;
  }
}

void Compiler::compile_steps() {
  s::size_t functions = mUnit.used_functions.size();
  for (s::size_t i = 0; i < mUnit.steps.size(); ++i)
    order_step(i);
  if (mUnit.used_functions.size() > functions)
    unsupported("a statement function in a specification expression");
}

// Compiles a step after those it depends on, unless one of the dummies it
// needs has no argument.
void Compiler::order_step(s::size_t index) {
  s::vector<s::size_t> waiting{index};
  while (not waiting.empty()) {
    s::size_t at = waiting.back();
    if (not mUnit.steps[at].open) {
      mUnit.steps[at].open = true;
      StepNeeds needs = step_needs(EntryStep(mUnit.steps[at]));
      waiting.insert(waiting.end(), needs.steps.begin(), needs.steps.end());
      continue;
    }
    waiting.pop_back();
    if (mUnit.steps[at].done) continue;
    mUnit.steps[at].done = true;
    EntryStep step = mUnit.steps[at];
    if (not mUnit.source.entries.empty()) {
      StepNeeds needs = step_needs(step);
      if (needs.missing or
          s::ranges::any_of(needs.steps, [this](s::size_t i) {
            return mUnit.steps[i].skipped;
          })) {
        mUnit.steps[at].skipped = true;
        skip_step(step);
        continue;
      }
    }
    compile_step(step);
  }
}

Compiler::StepNeeds Compiler::step_needs(const EntryStep& step) {
  StepNeeds needs{{}, false};
  auto note_dummy = [&](s::string_view name) {
    auto ref = mUnit.refs.find(SymbolTable::key(name));
    if (ref != mUnit.refs.end() and not mUnit.results.contains(ref->first) and
        not mUnit.given.contains(ref->second))
      needs.missing = true;
  };
  note_dummy(step.name);
  if (step.after != EntryStep::NONE) needs.steps.push_back(step.after);
  s::vector<const ASTNode*> nodes{step.kind == EN::LENGTH ? step.length
                                                          : nullptr};
  if (step.kind == EN::ARRAY)
    for (const ASTNode* node : *mUnit.symbols->find(step.name)->get().dims) {
      auto* bound = static_cast<const Bound*>(node);
      nodes.push_back(bound->lower);
      nodes.push_back(bound->upper);
    }
  mLine = step.line;
  uset<const ASTNode*> bound;
  for (const ASTNode* node : nodes)
    bound.merge(loop_variables(node));
  while (not nodes.empty()) {
    const ASTNode* node = nodes.back();
    nodes.pop_back();
    if (bound.contains(node)) continue;
    s::vector<const ASTNode*> parts = operands(node);
    nodes.insert(nodes.end(), parts.begin(), parts.end());
    if (auto* element = dynamic_cast<const Indexing*>(node))
      node = element->variable;
    auto* var = dynamic_cast<const Var*>(node);
    if (var == nullptr) continue;
    auto sym = mUnit.symbols->find(var->name);
    if (sym and sym->get().is_param()) continue;
    note_dummy(var->name);
    cell(var->name, var->rtype);
    auto it = mUnit.last_steps.find(SymbolTable::key(var->name));
    if (it == mUnit.last_steps.end()) continue;
    const EntryStep& needed = mUnit.steps[it->second];
    if (needed.open and not needed.done)
      error("the declaration of " + quoted(step.name) + " depends on itself");
    needs.steps.push_back(it->second);
  }
  return needs;
}

// What the step would have prepared must not be used: an automatic object
// has what the last call left, a dummy may have an argument.
void Compiler::skip_step(const EntryStep& step) {
  s::uint32_t ref = step.kind == EN::ARRAY ? mChunk.arrays[step.index].ref
                                           : step.index;
  auto dummy = mUnit.refs.find(step.name);
  if (dummy == mUnit.refs.end() or mUnit.results.contains(step.name) or
      mUnit.given.contains(ref))
    emit(Op::LOSE_REF, {ref});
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
    // it may run while an argument list or a loop of the unit waits
    mUnit.arg_cells.clear();
    mUnit.trip_cells.clear();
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
  mUnit.trip_cells.clear();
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
    // one of an earlier block of a session refers to none of this
    if (to < first) continue;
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
    if (in_main()) mSession->undo.functions.push_back(&function);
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
  // one of an earlier block: it calls what that knew
  if (in_main() and function.index < mSession->undo.extent.functions)
    mSession->goes_back = true;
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
  // gfortran: "OPERATION argument at (1) must be a PURE function"
  if (name == "REDUCE" and not external and not mProcedures.contains(name))
    error("the intrinsic function 'REDUCE' needs a PURE function, which "
          "FORTRAN 77 does not have");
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
  if (node.known != nullptr)
    return push_constant(known_constant(*node.known), node.known->type);
  if (auto function = stmt_function(node.name))
    return visit_function(node, *function);
  if (auto info = intrinsic(node.name); info and node.rtype.type != TY::VOID)
    return visit_intrinsic(node, *info);
  need_value();
  Callee callee = this->callee(node);
  if (not callee.dummy) check_alternates(node, callee.index);
  push_operand(node.rtype, mChunk.code.size(), mDepth);
  mOperands.back().value.integer = mUnit.args;
  if (node.rtype.type == TY::CHARACTER) {
    emit_length(node.name, node.rtype);
    emit(Op::RESULT_S, {callee.dummy ? mEntryRoom
                                     : mSources[callee.index].room});
    mTemps = true;
  }
  for (const ASTNode* argument : node.arguments)
    push_scatter(argument);
  push_task(EK::CALL, &node);
  for (s::size_t i = node.arguments.size(); i-- > 0;)
    if (not is_alternate(node.arguments[i]))
      push_task(EK::ARGUMENT, node.arguments[i]);
}

void Compiler::finish_call(const Call& node) {
  Operand start = pop_operand();
  mUnit.args = static_cast<s::size_t>(start.value.integer);
  Callee callee = this->callee(node);
  FunType type = node.rtype;
  bool text = type.type == TY::CHARACTER;
  auto alternates = static_cast<s::size_t>(
      s::ranges::count_if(node.arguments, is_alternate));
  s::size_t count = node.arguments.size() - alternates + (text ? 1 : 0);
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

// A *label argument stands where the procedure has a dummy *, and no other
// one, but either list may be longer (gfortran).
void Compiler::check_alternates(const Call& node, s::uint32_t unit) {
  const s::vector<s::string_view>* dummies = mSources[unit].parameters;
  if (dummies == nullptr) return;
  s::size_t count = s::min(dummies->size(), node.arguments.size());
  for (s::size_t i = 0; i < count; ++i) {
    bool star = (*dummies)[i] == "*";
    if (star == is_alternate(node.arguments[i])) continue;
    error("argument " + s::to_string(i + 1) + " of " + quoted(node.name) +
          (star ? " must be an alternate return: the dummy argument is '*'"
                : " is an alternate return, but the dummy argument is " +
                      quoted((*dummies)[i])));
  }
}

// CALL S(A, *10, *20): RETURN 2 in S goes to 20 (ADR-055).
void Compiler::call_statement(const Call& node) {
  if (not intrinsic_call(node)) compile_expr(&node);
  free_temps();
  s::vector<int> labels;
  for (const ASTNode* argument : node.arguments)
    if (is_alternate(argument))
      labels.push_back(static_cast<const AltReturn*>(argument)->target);
  if (labels.empty()) return;
  emit(Op::RETURN_INDEX);
  emit(Op::JUMP_TABLE, {static_cast<s::uint32_t>(labels.size())});
  for (int label : labels)
    jump_to(label);
}

// RETURN index, or a plain RETURN or END. Without a dummy * in any of the
// unit's lists the index means nothing (gfortran).
void Compiler::return_statement(const ASTNode* index) {
  // a main program's RETURN is its END (gfortran)
  if (mUnit.source.parameters == nullptr) return emit(Op::HALT);
  if (mUnit.source.alternates) {
    if (index != nullptr) {
      require(index, {TY::INTEGER}, "an alternate RETURN index");
      compile_as(index, FunType(TY::INTEGER));
      free_temps();
    } else {
      emit_value(0, Op::CONST_I);
    }
    emit(Op::SET_INDEX);
  }
  emit(Op::RETURN);
}

// ------------------------------------------------------------------
// actual arguments: each leaves a Ref on the stack
// ------------------------------------------------------------------

void Compiler::argument(const ASTNode* node) {
  if (auto* n = dynamic_cast<const Var*>(node)) return variable_argument(*n);
  // the elements after a section that needs no copy may be used, too; one in
  // parentheses is always copied, and not back
  auto* paren = dynamic_cast<const UnaryOp*>(node);
  bool copies = paren != nullptr and paren->op == UOP::PAREN and
                is_section(paren->expr);
  const ASTNode* section = copies ? paren->expr : node;
  if (copies or is_section(node)) {
    push_task(EK::ARRAY_REF, node);
    s::size_t task = mTasks.size() - 1;
    mTasks[task].count = push_gathered(
        section, copies or indexing_of(section).constant);
    return;
  }
  if (auto* n = dynamic_cast<const Indexing*>(node);
      n != nullptr and not n->constant) {
    push_task(EK::ARG_ELEMENT, n);
    return push_subscripts(*n);
  }
  auto* sub = dynamic_cast<const Substring*>(node);
  if (sub != nullptr and is_variable_node(sub)) {
    push_task(EK::ARG_SUBSTR, sub);
    push_bounds(*sub);
    return push_task(EK::ARGUMENT, sub->target);
  }
  if (auto* n = dynamic_cast<const UnaryOp*>(node);
      n != nullptr and n->op == UOP::PAREN and is_array(n->expr)) {
    auto& var = static_cast<const Var&>(*n->expr);
    if (is_constant_array(var.name)) return constant_argument(var);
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
  if (first_array(node) != NO_ARRAY) {
    push_task(EK::ARRAY_REF, node);
    s::size_t task = mTasks.size() - 1;
    mTasks[task].count = push_array(node, type_of(node));
    return;
  }
  push_task(EK::ARG_VALUE, node);
  push_task(EK::VISIT, node);
}

void Compiler::variable_argument(const Var& node) {
  if (is_function_dummy(node.name)) return cell_argument(cell(node.name,
                                                              node.rtype));
  s::string name = SymbolTable::key(node.name);
  auto sym = mUnit.symbols->find(name);
  if (sym and sym->get().is_constant_array()) return constant_argument(node);
  if (sym and sym->get().is_param()) {
    push_task(EK::ARG_VALUE, &node);
    return push_task(EK::VISIT, &node);
  }
  need_value();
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

// A copy of the elements of a PARAMETER: the procedure may change it.
void Compiler::constant_argument(const Var& node) {
  s::uint32_t index = array_index(node);
  emit(Op::ARRAY_DATA, {index});
  emit(Op::DROP);
  emit(Op::ARG_ELEM, {index});
  emit(Op::ARG_COPY);
  mTemps = true;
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
  s::uint32_t offset = shared_cell();
  auto size = static_cast<s::uint32_t>(value.type.size);
  emit_store(Place{value.type, PK::FIXED, offset, NO_REF});
  emit(Op::ARG_CELL, {offset, size, size});
}

} // namespace f77i
