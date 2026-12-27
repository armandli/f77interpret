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
  return find_variable(node, [&env](const Var& var) {
    auto sym = env.symbols.find(var.name);
    return not env.loop(var.name) and
           (not sym or not (sym->get().is_array() or sym->get().is_param()));
  }) != nullptr;
}

s::string not_finite(double value) {
  return "a constant expression has the value " +
         s::string(s::isnan(value) ? "NaN" : "Infinity");
}

} // namespace

s::optional<ConstantValue> constant_value(
    const ASTNode& node,
    const ConstantEnv& env)
{
  return Compiler::constant_value(node, env);
}

s::optional<ConstantArray> constant_array(
    const ASTNode& node,
    const ConstantEnv& env,
    FunType type)
{
  return Compiler::constant_array(node, env, type);
}

ConstantValue element_value(const ConstantArray& array, s::size_t i) {
  const char* at = array.bytes.data() + i * array.type.size;
  if (array.type.type == TY::CHARACTER)
    return ConstantValue{.type = array.type,
                         .text = s::string(at, array.type.size)};
  Constant value = stored_value(at, array.type);
  return ConstantValue{array.type, static_cast<s::int64_t>(value.integer),
                       value.re, value.im};
}

// The value of node that compute finds with a compiler of its own.
template <typename Value, typename Compute>
s::optional<Value> Compiler::evaluate(
    const ASTNode& node,
    const ConstantEnv& env,
    Compute compute)
{
  // the shape of the constructor would depend on which of them is meant
  for (s::string_view name : constructor_loops(&node))
    if (env.loop(name))
      throw compile_error("the variable " + quoted(name) + " of an implied DO "
                          "in an array constructor is that of an implied DO "
                          "around it, too");
  try {
    return compute();
  } catch (const not_constant&) {
    return s::nullopt;
  } catch (const compile_error& e) {
    if (names_scalar(&node, env)) return s::nullopt;
    throw compile_error(bare(e.what()));
  } catch (const execution_error& e) {
    throw compile_error(bare(e.what()));
  }
}

s::optional<ConstantValue> Compiler::constant_value(
    const ASTNode& node,
    const ConstantEnv& env)
{
  Evaluation evaluation{.env = env};
  return evaluate<ConstantValue>(
      node, env, [&]() -> s::optional<ConstantValue> {
        Compiler compiler(evaluation);
        if (compiler.first_array(&node) != NO_ARRAY) return s::nullopt;
        return compiler.value_of(&node);
      });
}

s::optional<ConstantArray> Compiler::constant_array(
    const ASTNode& node,
    const ConstantEnv& env,
    FunType type,
    s::uint64_t* trips)
{
  Evaluation evaluation{.env = env, .trips = trips};
  return evaluate<ConstantArray>(node, env, [&] {
    Compiler compiler(evaluation);
    return compiler.first_array(&node) != NO_ARRAY
        ? compiler.elements_of(&node, type) : compiler.scalar_of(&node, type);
  });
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
  auto sym = mUnit.symbols->find(name);
  if (sym and sym->get().is_constant_array())
    return constant_cell(name, *sym->get().param);
  Cell cell{type, 0, static_cast<s::uint32_t>(type.size), SCALAR, NO_REF};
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

// A PARAMETER that is an array. It has no storage: the VM reads the elements
// where the parser has put them.
Compiler::Cell Compiler::constant_cell(
    s::string_view name,
    const Param& param)
{
  const ConstantArray& array = *param.array;
  auto size = static_cast<s::uint32_t>(array.type.size);
  Cell cell{array.type, 0, static_cast<s::uint32_t>(array.bytes.size()),
            SCALAR, NO_REF};
  ArrayDesc desc{SymbolTable::key(name), {}, array.count, array.type, 0,
                 cell.extent, NO_REF, 0, false, false, false};
  desc.constant = param.array;
  s::uint64_t stride = size;
  for (auto [lower, upper] : array.dims) {
    ArrayDim dim{lower, upper, 0, stride};
    dim.extent = dim.declared();
    stride *= dim.extent;
    desc.dims.push_back(dim);
  }
  cell.array = add_array(s::move(desc));
  return cell;
}

// Whether the subscripts of element, one of a PARAMETER, are the top operands
// and constant: its value is there instead of them then. A subscript outside
// the bounds is left to the VM.
bool Compiler::constant_element(const Indexing& element) {
  auto sym = mUnit.symbols->find(element.variable->name);
  const ConstantArray& array = *sym->get().param->array;
  s::size_t rank = element.indexes->indexes.size();
  // subscripted_array reports it
  if (rank != array.dims.size()) return false;
  auto first = mOperands.end() - static_cast<s::ptrdiff_t>(rank);
  s::uint64_t at = 0;
  s::uint64_t stride = 1;
  for (s::size_t i = 0; i < rank; ++i) {
    const Operand& index = first[static_cast<s::ptrdiff_t>(i)];
    auto [lower, upper] = array.dims[i];
    if (index.kind != OK::CONSTANT or index.value.integer < lower or
        index.value.integer > upper)
      return false;
    at += static_cast<s::uint64_t>(index.value.integer - lower) * stride;
    stride *= static_cast<s::uint64_t>(upper - lower + 1);
  }
  if (array.count == 0) return false;
  drop(*first);
  mOperands.erase(first, mOperands.end());
  ConstantValue value = element_value(array, at);
  push_constant(known_constant(value), value.type);
  return true;
}

// Runs the code for a value of type.
Constant Compiler::run_constant(FunType type) {
  emit(Op::HALT);
  mChunk.stack_size = mMaxDepth;
  s::istringstream in;
  s::ostringstream out;
  VMOptions options;
  options.max_elements = MAX_ELEMENTS;
  options.trips = mEvaluation->trips;
  VM vm(mChunk, in, out, out, nullptr, s::move(options));
  return slot_constant(vm.evaluate(), type);
}

ConstantValue Compiler::value_of(const ASTNode* node) {
  Operand operand = compile_expr(node);
  FunType type = operand.type;
  if (operand.kind != OK::CONSTANT)
    operand.value = run_constant(type);
  const Constant& value = operand.value;
  for (double part : {value.re, value.im})
    if (not s::isfinite(part)) error(not_finite(part));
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
            sym and sym->get().is_param() and not sym->get().is_array() and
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

// The value of node, a scalar, converted to type.
ConstantArray Compiler::scalar_of(const ASTNode* node, FunType type) {
  ConstantArray out{.count = 1, .type = type};
  ConstantValue value = value_of(node);
  s::string bytes;
  if (type.type == TY::CHARACTER) {
    bytes = s::move(value.text);
    out.type = FunType(TY::CHARACTER, bytes.size());
  } else {
    Operand operand{known_constant(value), value.type, 0, 0, OK::CONSTANT,
                    is_hollerith(node)};
    append_value(bytes, operand.hollerith ? hollerith_value(operand, type)
                                          : in_range(operand, type, "a"),
                 type);
  }
  out.bytes.assign(bytes.begin(), bytes.end());
  return out;
}

// The elements of node, an array, converted to type; texts keep their length.
ConstantArray Compiler::elements_of(const ASTNode* node, FunType type) {
  if (type.type == TY::CHARACTER) type = type_of(node);
  s::size_t base = mTasks.size();
  push_task(EK::ARRAY_DATA, nullptr);
  s::uint32_t index = push_array(node, type);
  mTasks[base].count = index;
  run_tasks(base);
  emit(Op::HALT);
  mChunk.stack_size = mMaxDepth;
  s::istringstream in;
  s::ostringstream out;
  VMOptions options;
  options.max_elements = MAX_ELEMENTS;
  options.trips = mEvaluation->trips;
  VM vm(mChunk, in, out, out, nullptr, s::move(options));
  const Slot* slots = vm.evaluate();
  if (type.type == TY::CHARACTER) type = FunType(TY::CHARACTER, slots[2]);
  ConstantArray array{.count = static_cast<s::size_t>(slots[1]), .type = type};
  for (const ArrayDim& dim : vm.dims(index))
    array.dims.push_back(
        ConstantArray::Dim{1, static_cast<s::int64_t>(dim.extent)});
  // a small array is in the storage, where nothing is aligned
  array.bytes.resize(array.count * type.size);
  if (not array.bytes.empty())
    s::memcpy(array.bytes.data(), reinterpret_cast<const void*>(
                                      static_cast<s::uintptr_t>(slots[0])),
              array.bytes.size());
  bool real = type.type == TY::REAL or type.type == TY::DOUBLE or
              type.type == TY::COMPLEX;
  for (s::size_t i = 0; real and i < array.count; ++i) {
    ConstantValue value = element_value(array, i);
    for (double part : {value.re, value.im})
      if (not s::isfinite(part)) error(not_finite(part));
  }
  return array;
}

// The value of node, or those of its elements.
s::vector<s::int64_t> Compiler::integers_of(const ASTNode* node) {
  if (first_array(node) == NO_ARRAY) return {value_of(node).integer};
  return integers_in(elements_of(node, WIDE));
}

// The elements of an array of INTEGER*8.
s::vector<s::int64_t> Compiler::integers_in(const ConstantArray& array) {
  s::vector<s::int64_t> values(array.count);
  if (not values.empty())
    s::memcpy(values.data(), array.bytes.data(), array.bytes.size());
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
