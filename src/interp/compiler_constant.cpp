#include <compiler.h>

#include <cmath>
#include <cstring>

#include <algorithm>
#include <sstream>
#include <utility>
#include <vector>

#include <vm.h>

// Constant expressions with arrays (ADR-062): SUM(SHAPE(A)), SIZE(A(1:3, :)).
// The parser asks for the value of one while it reads the declarations. A
// compiler of its own compiles the expression, and a VM of its own runs what
// is not a constant then. It has the symbols of the unit, but no variables:
// the arrays have a shape and no elements.

namespace f77i {

namespace {

constexpr FunType WIDE(TY::INTEGER, 8);
// gfortran's limit of an array constructor
constexpr s::uint64_t MAX_ELEMENTS = 65535;

// Without "line 0: ", which has no meaning here.
s::string bare(s::string_view message) {
  return s::string(message.substr(message.find(": ") + 2));
}

// Whether node names a variable that is no array, or none yet: a later
// DIMENSION may change what it means.
bool names_scalar(const ASTNode* node, const ConstantEnv& env) {
  s::vector<const ASTNode*> todo{node};
  while (not todo.empty()) {
    const ASTNode* next = todo.back();
    todo.pop_back();
    if (auto* var = dynamic_cast<const Var*>(next)) {
      auto sym = env.symbols.find(var->name);
      if (env.loop(var->name)) continue;
      if (not sym or not (sym->get().is_array() or sym->get().is_param()))
        return true;
    }
    for (const ASTNode* part : operands(next))
      if (part != nullptr) todo.push_back(part);
  }
  return false;
}

} // namespace

s::optional<ConstantValue> constant_value(
    const ASTNode& node,
    const ConstantEnv& env)
{
  return Compiler::constant_value(node, env);
}

s::optional<ConstantValue> Compiler::constant_value(
    const ASTNode& node,
    const ConstantEnv& env)
{
  Evaluation evaluation{env};
  try {
    Compiler compiler(evaluation);
    if (compiler.first_array(&node) != NO_ARRAY) return s::nullopt;
    return compiler.value_of(&node);
  } catch (const not_constant&) {
    return s::nullopt;
  } catch (const compile_error& e) {
    if (names_scalar(&node, env)) return s::nullopt;
    throw compile_error(bare(e.what()));
  } catch (const execution_error& e) {
    throw compile_error(bare(e.what()));
  }
}

Compiler::Compiler(Evaluation& evaluation)
  : mMap(nullptr), mEvaluation(&evaluation)
{
  mUnit.symbols = &evaluation.env.symbols;
  mChunk.units.push_back(UnitDesc{{}, FunType(TY::VOID), 0, 0, 0, 0, 0, 0, 0,
                                  0, 0, 0});
}

// The shape of an array, the type of another variable.
Compiler::Cell Compiler::inquired_cell(s::string_view name, FunType type) {
  Cell cell{type, 0, static_cast<s::uint32_t>(type.size), SCALAR, NO_REF};
  auto sym = mUnit.symbols->find(name);
  if (type.varlen) cell.ref = add_ref(name);
  if (not sym or not sym->get().is_array()) return cell;
  const s::vector<ASTNode*>& dims = *sym->get().dims;
  bool fixed = s::ranges::all_of(dims, [this](const ASTNode* bound) {
    return is_constant(bound) and dynamic_cast<const Star*>(
        static_cast<const Bound*>(bound)->upper) == nullptr;
  });
  if (not fixed and cell.ref == NO_REF) cell.ref = add_ref(name);
  ArrayDesc desc = fixed ? array_shape(name, type, dims)
                         : ref_array(name, type, dims, cell.ref);
  desc.ref = cell.ref;
  cell.extent = desc.extent;
  cell.array = add_array(s::move(desc));
  return cell;
}

// Runs the code for a value of type.
Constant Compiler::run_constant(FunType type) {
  emit(Op::HALT);
  mChunk.stack_size = mMaxDepth;
  s::istringstream in;
  s::ostringstream out;
  VMOptions options;
  options.max_elements = MAX_ELEMENTS;
  VM vm(mChunk, in, out, out, nullptr, s::move(options));
  return slot_constant(vm.evaluate(), type);
}

ConstantValue Compiler::value_of(const ASTNode* node) {
  Operand operand = compile_expr(node);
  FunType type = operand.type;
  if (operand.kind != OK::CONSTANT)
    operand.value = run_constant(type);
  const Constant& value = operand.value;
  if (not s::isfinite(value.re) or not s::isfinite(value.im))
    error("a constant expression has the value " +
          s::string(s::isnan(value.re) or s::isnan(value.im) ? "NaN"
                                                             : "Infinity"));
  // of its own kind the parser checks it, where that matters
  need_range(value, type.type == TY::INTEGER ? WIDE : type);
  ConstantValue out{type, static_cast<s::int64_t>(value.integer), value.re,
                    value.im};
  if (type.type != TY::CHARACTER) return out;
  out.text = constant_text(value);
  out.type = FunType(TY::CHARACTER, out.text.size());
  return out;
}

// The value of a PARAMETER, kept in its node after those it depends on.
ConstantValue Compiler::value_of(const Param& param, Evaluation& evaluation) {
  s::vector<const Param*> waiting{&param};
  while (not waiting.empty()) {
    const Param* next = waiting.back();
    s::size_t size = waiting.size();
    s::vector<const ASTNode*> todo{next->value};
    while (next->known == nullptr and not todo.empty()) {
      const ASTNode* node = todo.back();
      todo.pop_back();
      if (auto* var = dynamic_cast<const Var*>(node))
        if (auto sym = evaluation.env.symbols.find(var->name);
            sym and sym->get().is_param() and
            sym->get().param->known == nullptr)
          waiting.push_back(sym->get().param);
      for (const ASTNode* part : operands(node))
        if (part != nullptr) todo.push_back(part);
    }
    if (waiting.size() != size) continue;
    waiting.pop_back();
    if (next->known != nullptr) continue;
    Compiler compiler(evaluation);
    compiler.define_param(*next);
    const ParamValue& found = compiler.param_value(next->name);
    ConstantValue value{found.type,
                        static_cast<s::int64_t>(found.value.integer),
                        found.value.re, found.value.im};
    if (found.type.type == TY::CHARACTER)
      value.text = compiler.constant_text(found.value);
    next->known = s::make_unique<const ConstantValue>(s::move(value));
  }
  return *param.known;
}

// Gives the PARAMETER name its value, if it has none yet.
void Compiler::define_known(s::string_view name) {
  s::string key = SymbolTable::key(name);
  if (mUnit.params.contains(key)) return;
  ConstantValue value =
      value_of(*mUnit.symbols->find(key)->get().param, *mEvaluation);
  mUnit.params.emplace(key, ParamValue{known_constant(value), value.type});
}

// The value of node, or those of its elements.
s::vector<s::int64_t> Compiler::integers_of(const ASTNode* node) {
  if (first_array(node) == NO_ARRAY) return {value_of(node).integer};
  s::size_t base = mTasks.size();
  push_task(EK::ARRAY_DATA, nullptr);
  mTasks[base].count = push_array(node, WIDE);
  run_tasks(base);
  emit(Op::HALT);
  mChunk.stack_size = mMaxDepth;
  s::istringstream in;
  s::ostringstream out;
  VMOptions options;
  options.max_elements = MAX_ELEMENTS;
  VM vm(mChunk, in, out, out, nullptr, s::move(options));
  const Slot* slots = vm.evaluate();
  // a small array is in the storage, where nothing is aligned for them
  s::vector<s::int64_t> values(static_cast<s::size_t>(slots[1]));
  if (not values.empty())
    s::memcpy(values.data(), reinterpret_cast<const void*>(
                                 static_cast<s::uintptr_t>(slots[0])),
              values.size() * sizeof values.front());
  return values;
}

// The same for a node in the expression that is evaluated; nullopt if they
// are not constant.
s::optional<s::vector<s::int64_t>> Compiler::known_integers(
    const ASTNode* node)
{
  if (mEvaluation == nullptr) return s::nullopt;
  if (auto it = mEvaluation->values.find(node);
      it != mEvaluation->values.end())
    return it->second;
  if (mEvaluation->depth == Evaluation::MAX_DEPTH)
    error("too many array functions within each other");
  s::optional<s::vector<s::int64_t>> values;
  ++mEvaluation->depth;
  try {
    values = Compiler(*mEvaluation).integers_of(node);
  } catch (const not_constant&) {
  }
  --mEvaluation->depth;
  mEvaluation->values.emplace(node, values);
  return values;
}

} // namespace f77i
