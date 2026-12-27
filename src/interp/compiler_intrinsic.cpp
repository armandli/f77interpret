#include <compiler.h>

#include <cmath>

#include <algorithm>
#include <bit>
#include <utility>

#include <arith.h>
#include <const_math.h>
#include <intrinsics.h>
#include <random_state.h>
#include <typing.h>

// References to intrinsic functions, CALLs of intrinsic subroutines, and
// intrinsic functions as actual arguments (ADR-050).

namespace f77i {

namespace {

constexpr FunType WIDE(TY::INTEGER, 8);
constexpr FunType TEXT(TY::CHARACTER, VT::VARLEN);
// longest text a constant reference makes at compile time
constexpr s::size_t MAX_FOLDED_TEXT = 1 << 20;

// Runs a native for constant arguments. What cannot be computed is left to
// run time.
struct FoldEnv final : NativeEnv {
  struct failure {};

  char* native_text(s::size_t size) override {
    if (size > MAX_FOLDED_TEXT) throw failure{};
    text.resize(size);
    return text.data();
  }
  [[noreturn]] void native_error(s::string_view) override { throw failure{}; }
  s::string native_calls() override { return {}; }

  s::string text;
};

// Its value differs from call to call, or it changes something.
bool is_impure(IF f) {
  return f == IF::RAND or f == IF::IRAND or f == IF::SRAND or
         f == IF::SYSTEM_CLOCK;
}

// A function of one REAL value that fold_intrinsic does not know, or not for
// every angle.
bool is_transcendental(IF f) {
  switch (f) {
  case IF::SIN: case IF::COS: case IF::TAN: case IF::GAMMA:
  case IF::LOG_GAMMA: case IF::ERF: case IF::ERFC: case IF::ERFC_SCALED:
    return true;

  default:
    return false;
  }
}

bool compares_unsigned(IF f) {
  return f == IF::BGE or f == IF::BGT or f == IF::BLE or f == IF::BLT;
}

// Number of arguments the natives of f take when count are given: optional
// ones have a default.
s::size_t native_arguments(IF f, s::size_t count) {
  switch (f) {
  case IF::INDEX: case IF::SCAN: case IF::VERIFY:
  case IF::SELECTED_REAL_KIND:
    return 3;

  case IF::RAND: case IF::IRAND:
    return 1;

  default:
    return count;
  }
}

// The type natives take argument i in: first is that of the first one,
// common the one of all.
FunType native_argument(IF f, s::size_t i, FunType first, FunType common) {
  switch (f) {
  case IF::CHAR: case IF::MASKL: case IF::MASKR: case IF::SELECTED_INT_KIND:
  case IF::SELECTED_LOGICAL_KIND: case IF::SELECTED_REAL_KIND:
  case IF::IS_IOSTAT_END: case IF::IS_IOSTAT_EOR:
    return WIDE;

  case IF::ISHFT: case IF::ISHFTC: case IF::ROTATE: case IF::SHIFTL:
  case IF::SHIFTR: case IF::RSHIFT: case IF::IBSET: case IF::IBCLR:
  case IF::IBITS: case IF::BTEST: case IF::SCALE: case IF::SET_EXPONENT:
  case IF::REPEAT:
    return i == 0 ? first : WIDE;

  case IF::DSHIFTL: case IF::DSHIFTR:
    return i < 2 ? common : WIDE;

  case IF::BESSEL_JN: case IF::BESSEL_YN:
    return i == 0 ? WIDE : common;

  case IF::INDEX: case IF::SCAN: case IF::VERIFY: case IF::MERGE:
    return i < 2 ? first : FunType(TY::LOGICAL);

  // of the second one only the sign matters: it must not become 0
  case IF::NEAREST:
    return i == 0 ? first : FunType(TY::DOUBLE);

  case IF::DPROD:
    return FunType(TY::DOUBLE);

  case IF::RAND: case IF::IRAND: case IF::SRAND:
    return FunType(TY::INTEGER);

  default:
    return common;
  }
}

// How many of count arguments decide the common type.
s::size_t common_arguments(IF f, s::size_t count) {
  if (f == IF::DSHIFTL or f == IF::DSHIFTR) return s::min<s::size_t>(count, 2);
  return count;
}

} // namespace

// ------------------------------------------------------------------
// types
// ------------------------------------------------------------------

// The intrinsic function a reference to name is one to.
s::optional<s::reference_wrapper<const IntrinsicInfo>> Compiler::intrinsic(
    s::string_view name) const
{
  s::string key = SymbolTable::key(name);
  if (mUnit.refs.contains(key)) return s::nullopt;
  auto sym = mUnit.symbols->find(key);
  if (sym and (sym->get().external or sym->get().overloaded))
    return s::nullopt;
  if (auto info = find_intrinsic(key)) return info;
  return find_gnu_intrinsic(key);
}

// The type of a node the parser left UNKNOWN: a reference to an intrinsic
// whose name has another type has the intrinsic's own (ADR-024), and what it
// is an operand of follows.
FunType Compiler::unknown_type(const ASTNode* node) {
  auto known = [this](const ASTNode* n) {
    return n == nullptr or node_type(n).type != TY::UNKNOWN or
           mTypes.contains(n);
  };
  s::vector<const ASTNode*> open{node};
  while (not open.empty()) {
    const ASTNode* next = open.back();
    if (known(next)) {
      open.pop_back();
      continue;
    }
    s::size_t size = open.size();
    for (const ASTNode* part : operands(next))
      if (not known(part)) open.push_back(part);
    if (open.size() == size) mTypes.emplace(next, own_type(next));
  }
  return mTypes.at(node);
}

// The type of a node from those of its operands.
FunType Compiler::own_type(const ASTNode* node) {
  if (auto* unary = dynamic_cast<const UnaryOp*>(node))
    return type_of(unary->expr);
  if (auto* binary = dynamic_cast<const BinaryOp*>(node)) {
    FunType left = type_of(binary->left);
    FunType right = type_of(binary->right);
    if (is_relational(binary->op)) return FunType(TY::LOGICAL);
    if (binary->op == BOP::CAT) return concat_type(left, right);
    if (left.type == TY::LOGICAL) return logical_type(left, right);
    return arith_type(left, right);
  }
  if (node->is_constructor()) {
    const ASTNode* first = first_item(static_cast<const ArrayConstructor&>(
        *node));
    return first == nullptr ? FunType(TY::UNKNOWN) : type_of(first);
  }
  auto* call = dynamic_cast<const Call*>(node);
  if (call == nullptr) return FunType(TY::UNKNOWN);
  if (call->known != nullptr) return call->known->type;
  auto info = intrinsic(call->name);
  const s::vector<ASTNode*>& args = call->arguments;
  if (not info or args.empty())
    return info ? info->get().fixed : FunType(TY::UNKNOWN);
  if (same_name(call->name, "TRANSFER")) return type_of(args[1]);
  s::string call_name(call->name);
  s::size_t kind = info->get().kind_index;
  s::vector<FunType> types;
  for (s::size_t i = 0; i < args.size() and (kind == 0 or i < kind); ++i)
    types.push_back(type_of(args[i]));
  if (types.size() > 1 and is_boz(args[0])) types[0] = types[1];
  FunType result = intrinsic_result(*info, types);
  if (info->get().rule == IR::OTHER)
    unsupported("the intrinsic function " + quoted(call_name));
  if (kind == 0 or kind >= args.size() or args[kind] == nullptr) return result;
  require(args[kind], {TY::INTEGER}, "KIND argument of " + call_name);
  Operand value = compile_expr(args[kind]);
  drop(value);
  if (value.kind != OK::CONSTANT)
    error("KIND argument of " + call_name + " must be a constant");
  TY type = info->get().rule == IR::FIXED ? result.type : TY::REAL;
  auto size = static_cast<s::size_t>(value.value.integer);
  if (type == TY::CHARACTER and (size == 1 or size == 4)) return result;
  s::optional<FunType> sized =
      sized_type(type, type == TY::COMPLEX ? 2 * size : size);
  if (not sized)
    bad_constant("invalid kind " +
                 s::to_string(static_cast<s::int64_t>(value.value.integer)) +
                 " for " + type_keyword(type) + " in " + call_name);
  return *sized;
}

// ------------------------------------------------------------------
// references
// ------------------------------------------------------------------

void Compiler::visit_intrinsic(const Call& node, const IntrinsicInfo& info) {
  s::string name = SymbolTable::key(node.name);
  s::optional<IF> function = intrinsic_function(name);
  if (not function) unsupported("the intrinsic function " + quoted(name));
  IF f = *function;
  if (product_array(&node) != NO_ARRAY)
    error("the array that " + quoted(node.name) +
          " gives is where a scalar is needed");
  check_arguments(node, info);
  FunType result = type_of(&node);
  const s::vector<ASTNode*>& args = node.arguments;
  s::size_t count = info.kind_index == 0
      ? args.size() : s::min<s::size_t>(args.size(), info.kind_index);
  while (count > 0 and args[count - 1] == nullptr)
    --count;
  if (uses_state(f) or is_impure(f) or f == IF::LOC or f == IF::ELAPSED or
      f == IF::DTIME)
    need_value();
  if (uses_state(f)) {
    auto subroutine = find_intrinsic_subroutine(name);
    return visit_system(
        f, node,
        subroutine ? subroutine->get().arguments()
                   : s::span<const DummyInfo>(),
        result);
  }
  // what the parser did not check: the value for a KIND it did not fold
  // (ICHAR(CHAR(200), 1) is -56) and the conversion of one it did not fold
  bool late_kind = info.kind_index != 0 and info.kind_index < args.size() and
                   args[info.kind_index] != nullptr and
                   node_type(&node).type == TY::UNKNOWN and f != IF::ICHAR;
  if (late_kind or (result.type == TY::INTEGER and
                    (f == IF::CONVERT or f == IF::NINT or f == IF::FLOOR or
                     f == IF::CEILING)))
    push_task(EK::RANGE, nullptr, result);
  switch (f) {
  case IF::INQUIRY:
    return visit_inquiry(name, args[0], result);

  case IF::SIZEOF:
    return visit_sizeof(node, result);

  case IF::LEN:
    return visit_len(args[0], result);

  case IF::SIZE: case IF::LBOUND: case IF::UBOUND:
    return visit_bound(f, node, count, result);

  case IF::SUM: case IF::PRODUCT: case IF::MAXVAL: case IF::MINVAL:
  case IF::ALL: case IF::ANY: case IF::COUNT: case IF::DOT_PRODUCT:
  case IF::PARITY: case IF::IALL: case IF::IANY: case IF::IPARITY:
  case IF::NORM2: case IF::MAXLOC: case IF::MINLOC: case IF::FINDLOC:
    return visit_reduction(f, node, result);

  case IF::IS_CONTIGUOUS:
    if (rank_of(args[0]) == 0) no_array(node, 0);
    if (not is_section(args[0]) or simply_contiguous(args[0]))
      return push_constant(Constant{.integer = 1}, result);
    push_task(EK::BOUND, &node, result, BOUND_CONTIGUOUS);
    push_task(EK::DEFAULT, nullptr, WIDE);
    return push_task(EK::PRODUCE, args[0]);

  case IF::CONVERT:
    return push_argument(args[0], result);

  case IF::TRANSFER:
    return visit_transfer(node, result);

  case IF::OUT_OF_RANGE:
    return visit_out_of_range(node, count, result);

  case IF::COMPLEX:
    if (count == 1 and not is_boz(args[0]))
      return push_argument(args[0], result);
    push_task(EK::COMPLEX, &node, result);
    for (s::size_t i = 2; i-- > 0;)
      push_argument(i < count ? args[i] : nullptr,
                    real_of_size(result.size / 2));
    return;

  // their argument is a Ref
  case IF::LOC: case IF::ELAPSED: case IF::DTIME:
    if (f != IF::LOC) {
      check_time_argument(node);
      push_scatter(args[0]);
    }
    push_ref_function(f, result, 0);
    if (f != IF::LOC or not is_section(args[0]))
      return push_task(EK::ARGUMENT, args[0]);
    push_task(EK::ARRAY_REF, args[0], result, product_array(args[0]));
    push_vector_gather(args[0]);
    return push_task(EK::PRODUCE, args[0]);

  case IF::ATAN: case IF::ATAND: case IF::ATANPI:
    if (count == 2) f = f == IF::ATAN ? IF::ATAN2
                      : f == IF::ATAND ? IF::ATAN2D : IF::ATAN2PI;

  // without SIZE
  break; case IF::ISHFTC:
    if (count == 2) f = IF::ROTATE;

  break; case IF::BESSEL_JN: case IF::BESSEL_YN:
    if (count == 3) unsupported("an array of orders in " + quoted(name));

  break; default:
    break;
  }
  FunType first = count > 0 ? type_of(args[0]) : result;
  FunType common(TY::UNKNOWN);
  for (s::size_t i = 0; i < common_arguments(f, count); ++i) {
    if (args[i] == nullptr or is_boz(args[i])) continue;
    FunType type = type_of(args[i]);
    if (common.type == TY::UNKNOWN) common = type;
    else if (common.type == type.type) common.size = s::max(common.size,
                                                            type.size);
    else common = arith_type(common, type);
  }
  if (common.type == TY::UNKNOWN) common = WIDE;
  if (common.type == TY::CHARACTER) common = TEXT;
  if (f == IF::MAX or f == IF::MIN) {
    // after each argument but the first the value so far is on the stack
    push_task(EK::CONVERT, nullptr, result);
    for (s::size_t i = count; i-- > 1;) {
      push_function(EK::EXTREME, f, common, 2);
      mTasks.back().node = args[0];
      push_argument(args[i], common);
    }
    return push_argument(args[0], common);
  }
  s::size_t taken = native_arguments(f, count);
  push_task(EK::CONVERT, nullptr, result);
  push_function(EK::FUNCTION, f, result, taken);
  for (s::size_t i = taken; i-- > 0;) {
    FunType type = native_argument(f, i, first, common);
    bool given = i < count and args[i] != nullptr;
    if (given and compares_unsigned(f)) {
      // kinds that differ are extended by zero bits
      s::size_t size = is_boz(args[i]) ? 8 : type_of(args[i]).size;
      push_function(EK::FUNCTION, IF::IBITS, WIDE, 3);
      push_task(EK::DEFAULT, nullptr, WIDE, 8 * size);
      push_task(EK::DEFAULT, nullptr, WIDE, 0);
      push_argument(args[i], WIDE);
    } else if (given) push_argument(args[i], type);
    else push_task(EK::DEFAULT, nullptr, type);
  }
}

// The value of a BOZ constant is its bits as those of type; no node is 0.
void Compiler::push_argument(const ASTNode* node, FunType type) {
  // of SIGNAL or ALARM: no other intrinsic takes one by value
  if (node != nullptr and is_procedure_name(node))
    return push_task(EK::HANDLER, node);
  if (node == nullptr) return push_task(EK::DEFAULT, nullptr, type);
  if (is_boz(node)) return push_task(EK::BOZ, node, type);
  push_visit_as(node, type);
}

void Compiler::boz_argument(const Lit& node, FunType type) {
  auto bits = boz_bits(node.value);
  Constant value;
  if (type.type == TY::REAL)
    value.re = s::bit_cast<float>(static_cast<s::uint32_t>(bits));
  else if (type.type == TY::DOUBLE)
    value.re = s::bit_cast<double>(static_cast<s::uint64_t>(bits));
  else
    value.integer = sign_extended(bits, type.size);
  push_constant(value, type);
}

// The top count operands are the arguments of f as its natives take them;
// its value takes their place. result chooses between natives for the same
// argument type.
void Compiler::finish_native(IF f, s::size_t count, FunType result) {
  auto first = mOperands.end() - static_cast<s::ptrdiff_t>(count);
  FunType type = count == 0 ? FunType(TY::VOID) : first->type;
  s::size_t code = count == 0 ? mChunk.code.size() : first->code;
  s::size_t depth = count == 0 ? mDepth : first->depth;
  if (mEvaluation != nullptr and f == IF::DIM and type.type == TY::INTEGER)
    f = IF::DIFFERENCE;
  s::optional<s::uint32_t> index = find_native(f, type, result);
  if (not index)
    unsupported("an intrinsic function of an argument of type " +
                type_text(type));
  const Native& native = natives()[*index];
  FunType given = native.result.size == 0 and
                          native.result.type != TY::VOID and
                          native.result.type != TY::CHARACTER
                      ? type : native.result;
  bool constant = count > 0 and not is_impure(f) and
                  s::all_of(first, mOperands.end(), [](const Operand& o) {
                    return o.kind == OK::CONSTANT;
                  });
  if (constant)
    if (s::optional<Constant> value = fold_native(
            native, s::span<const Operand>(&*first, count), given)) {
      if (given.type == TY::CHARACTER)
        given = FunType(TY::CHARACTER, value->length);
      mOperands.erase(first, mOperands.end());
      truncate(code, depth);
      return push_constant(*value, given);
    }
  mOperands.erase(first, mOperands.end());
  if (native.op == Op::NATIVE) {
    emit(Op::NATIVE, {*index}, native.pops);
    push_slots(native.pushes);
    if (given.type == TY::CHARACTER) mTemps = true;
    if (is_impure(f)) mCallEnd = mChunk.code.size();
  } else {
    emit(native.op);
  }
  push_operand(given, code, depth);
}

// MAX and MIN of the value so far and the next argument. gfortran merges
// constants in the first one, of whose precision the result is then.
void Compiler::finish_extreme(IF f, const ASTNode* first, FunType type) {
  finish_native(f, 2, type);
  if (mOperands.back().kind != OK::CONSTANT or type.type != TY::DOUBLE or
      type_of(first).type != TY::REAL)
    return;
  Operand value = pop_operand();
  int exponent = 0;
  double fraction = s::frexp(value.value.re, &exponent);
  value.value.re = s::scalbn(s::round(s::scalbn(fraction, 24)), exponent - 24);
  replace_constant(value, value.value, type);
}

// The value of a native for constant arguments, of type result.
s::optional<Constant> Compiler::fold_native(
    const Native& native,
    s::span<const Operand> args,
    FunType result)
{
  s::vector<Constant> values;
  s::vector<Slot> slots;
  for (const Operand& arg : args) {
    values.push_back(arg.value);
    need_range(arg.value, arg.type);
    auto [low, high] = constant_slots(arg.value, arg.type);
    slots.push_back(low);
    if (slot_count(arg.type) == 2) slots.push_back(high);
  }
  if (mEvaluation != nullptr)
    if (s::string fault = constant_fault(native, slots.data());
        not fault.empty())
      bad_constant(fault);
  if (auto value = fold_intrinsic(native.function, args[0].type, values))
    return value;
  // in REAL*8, rounded: closer to the exact value than the REAL*4 function
  if (result.type == TY::REAL and is_transcendental(native.function) and
      args[0].type.type == TY::REAL) {
    auto index = find_native(native.function, FunType(TY::DOUBLE),
                             FunType(TY::DOUBLE));
    Slot slot = to_slot(values[0].re);
    FoldEnv env;
    natives()[*index].call(env, &slot);
    Constant value;
    value.re = static_cast<float>(slot_r8(slot));
    return value;
  }
  slots.resize(s::max<s::size_t>(slots.size(), native.pushes));
  FoldEnv env;
  try {
    native.call(env, slots.data());
  } catch (const FoldEnv::failure&) {
    return s::nullopt;
  }
  return slot_constant(slots.data(), result);
}

// The slots of a value that is not a variable's; the text's address is that
// in Chunk::text.
s::pair<Slot, Slot> Compiler::constant_slots(
    const Constant& value,
    FunType type) const
{
  switch (type.type) {
  case TY::INTEGER: case TY::LOGICAL:
    return {to_slot(wrap_int(static_cast<s::int64_t>(value.integer),
                             type.size)), 0};

  case TY::REAL:
    return {to_slot(static_cast<float>(value.re)), 0};

  case TY::DOUBLE:
    return {to_slot(value.re), 0};

  case TY::COMPLEX:
    if (type.size == 16) return {to_slot(value.re), to_slot(value.im)};
    return {to_slot(Complex<float>{static_cast<float>(value.re),
                                   static_cast<float>(value.im)}), 0};

  default:
    return {static_cast<Slot>(reinterpret_cast<s::uintptr_t>(
                mChunk.text.data() + value.text)), value.length};
  }
}

Constant Compiler::slot_constant(const Slot* at, FunType type) {
  Constant value;
  switch (type.type) {
  case TY::INTEGER: case TY::LOGICAL:
    value.integer = slot_int(at[0]);

  break; case TY::REAL:
    value.re = slot_r4(at[0]);

  break; case TY::DOUBLE:
    value.re = slot_r8(at[0]);

  break; case TY::COMPLEX:
    if (type.size == 8) {
      value.re = slot_c8(at[0]).re;
      value.im = slot_c8(at[0]).im;
    } else {
      value.re = slot_r8(at[0]);
      value.im = slot_r8(at[1]);
    }

  break; default: {
    // it may be a part of Chunk::text, which add_text changes
    s::string text(reinterpret_cast<const char*>(
                       static_cast<s::uintptr_t>(at[0])),
                   static_cast<s::size_t>(at[1]));
    value.text = add_text(text);
    value.length = static_cast<s::uint32_t>(text.size());
  }
  }
  return value;
}

// CMPLX(X, Y): the parts are of the result's kind.
void Compiler::finish_complex(FunType type) {
  const Operand& re = mOperands[mOperands.size() - 2];
  const Operand& im = mOperands.back();
  if (type.size == 8) return finish_native(IF::COMPLEX, 2, type);
  Operand start = re;
  Constant value = re.value;
  value.im = im.value.re;
  bool constant = re.kind == OK::CONSTANT and im.kind == OK::CONSTANT;
  mOperands.resize(mOperands.size() - 2, start);
  if (constant) return replace_constant(start, value, type);
  // the two slots of the parts are the value
  push_operand(type, start.code, start.depth);
}

// The first operand holds what that of visit_call does.
void Compiler::push_ref_function(IF f, FunType result, s::size_t count) {
  push_operand(result, mChunk.code.size(), mDepth);
  mOperands.back().value.integer = mUnit.args;
  push_function(EK::REF_FUNCTION, f, result, count);
}

void Compiler::finish_ref_function(IF f, s::size_t count, FunType result) {
  for (; count > 0; --count)
    pop_operand();
  Operand start = pop_operand();
  mUnit.args = static_cast<s::size_t>(start.value.integer);
  s::uint32_t index = *find_native(f, FunType(TY::VOID), result);
  const Native& native = natives()[index];
  emit(Op::NATIVE, {index}, native.pops);
  push_slots(native.pushes);
  mCallEnd = mChunk.code.size();
  if (native.result.type == TY::CHARACTER) mTemps = true;
  push_operand(native.result, start.code, start.depth);
  if (result.type != TY::VOID) convert_top(result);
}

void Compiler::visit_system(
    IF f,
    const Call& node,
    s::span<const DummyInfo> dummies,
    FunType result)
{
  const s::vector<ASTNode*>& args = node.arguments;
  // the native takes what the subroutine has, but for the function's value
  auto is_variable = [&](s::size_t i) {
    return i < dummies.size() and dummies[i].use != DU::VALUE;
  };
  s::size_t values = 0;
  for (s::size_t i = 0; i < args.size(); ++i) {
    if (i < dummies.size()) check_dummy_argument(node, i, dummies[i]);
    if (not is_variable(i)) ++values;
    else push_scatter(args[i]);
  }
  push_ref_function(f, result, values);
  for (s::size_t i = args.size(); i-- > 0;) {
    if (is_variable(i)) {
      push_target(args[i], dummies[i]);
      continue;
    }
    FunType type = is_procedure_name(args[i]) ? WIDE : type_of(args[i]);
    push_argument(args[i], type.type == TY::CHARACTER ? TEXT
                         : type.type == TY::INTEGER ? WIDE : type);
  }
}

// The three slots of the Target for node, or for an omitted argument.
void Compiler::push_target(const ASTNode* node, const DummyInfo& dummy) {
  if (node == nullptr) return push_task(EK::TARGET, nullptr);
  FunType type = type_of(node);
  s::int64_t form = type.type == TY::CHARACTER
      ? 0 : static_cast<s::int64_t>(type.size);
  form += Target::LEAST * dummy.elements;
  if (dummy.use == DU::INPUT and not names_array(node)) {
    form += Target::COUNTED;
    push_task(EK::TARGET, nullptr, type, static_cast<s::size_t>(form));
    push_task(EK::ARRAY_DATA, nullptr);
    s::size_t task = mTasks.size() - 1;
    mTasks[task].count = push_array(node, type);
    return;
  }
  // the elements that the procedure declares; an array without an upper
  // bound, or of one element (ADR-048), has those of the actual argument
  if (is_array(node)) {
    auto& var = static_cast<const Var&>(*node);
    if (dummy.elements == 0 or
        not mChunk.arrays[cell(var.name, var.rtype).array].assumed)
      form += Target::COUNTED;
  }
  if (is_section(node)) form += Target::COUNTED;
  push_task(EK::TARGET, node, type, static_cast<s::size_t>(form));
  if (is_section(node)) push_gathered(node);
  else if ((form & Target::COUNTED) == 0) push_task(EK::ARGUMENT, node);
}

// Without a node the argument is omitted or, with a form other than 0, a
// temporary array whose first two slots are there.
void Compiler::finish_target(const ASTNode* node, s::size_t form) {
  if (node == nullptr and form == 0) {
    for (int i = 0; i < 2; ++i)
      emit_value(0, Op::CONST_I);
  } else if (node != nullptr and (form & Target::COUNTED) != 0) {
    emit(Op::ARRAY_DATA, {element_array(node)});
  }
  emit_value(form, Op::CONST_I);
}

// ------------------------------------------------------------------
// inquiries: the argument is not evaluated
// ------------------------------------------------------------------

// name is a key
void Compiler::visit_inquiry(
    s::string_view name,
    const ASTNode* node,
    FunType result)
{
  FunType type = type_of(node);
  if (s::optional<double> real = model_value(name, type)) {
    Constant value;
    value.re = *real;
    return push_constant(value, result);
  }
  s::optional<Int128> value;
  if (s::optional<long long> number = model_number(name, type))
    value = *number;
  auto* var = dynamic_cast<const Var*>(node);
  if (name == "KIND") {
    value = type.type == TY::CHARACTER ? 1
          : type.type == TY::COMPLEX ? type.size / 2 : type.size;
  } else if (name == "RANK") {
    if (var == nullptr and not is_section(node) and
        not node->is_constructor() and
        first_array(node) != NO_ARRAY)
      error("the argument of RANK must be a variable");
    value = rank_of(node);
  } else if (name == "STORAGE_SIZE" and not type.varlen) {
    value = 8 * type.size;
  }
  if (not value or type.type == TY::UNKNOWN)
    unsupported("this argument of the intrinsic function " + quoted(name));
  Constant constant;
  constant.integer = *value;
  push_constant(constant, result);
}

// ETIME and DTIME store in their first argument.
void Compiler::check_time_argument(const Call& node) const {
  const ASTNode* times = node.arguments[0];
  if (is_variable_node(times) and not may_define(times))
    error("argument 1 of " + quoted(node.name) + " must be a variable");
}

void Compiler::visit_len(const ASTNode* node, FunType result) {
  FunType type = type_of(node);
  if (type.type == TY::CHARACTER and not type.varlen) {
    Constant length;
    length.integer = type.size;
    return push_constant(length, result);
  }
  auto* element = dynamic_cast<const Indexing*>(node);
  auto* var = element != nullptr ? element->variable
                                 : dynamic_cast<const Var*>(node);
  if (var != nullptr and not is_function_dummy(var->name) and
      not mUnit.symbols->find(var->name)->get().is_param()) {
    push_operand(WIDE, mChunk.code.size(), mDepth);
    emit_length(var->name, type);
    return convert_top(result);
  }
  push_task(EK::CONVERT, nullptr, result);
  if (first_array(node) != NO_ARRAY) {
    push_task(EK::ARRAY_LENGTH, node);
    s::size_t task = mTasks.size() - 1;
    mTasks[task].count = push_array(node, type, false);
    return;
  }
  push_function(EK::FUNCTION, IF::LEN, result, 1);
  push_task(EK::VISIT, node);
}

// Tasks that leave the bytes of all elements of node.
void Compiler::push_array_text(const ASTNode* node, bool dense) {
  push_task(EK::ARRAY_TEXT, node);
  s::size_t task = mTasks.size() - 1;
  mTasks[task].count = push_array(node, type_of(node), dense);
}

void Compiler::visit_sizeof(const Call& node, FunType result) {
  FunType type = type_of(node.arguments[0]);
  if (type.type == TY::UNKNOWN)
    unsupported("this argument of the intrinsic function 'SIZEOF'");
  Constant size;
  size.integer = type.size;
  if (first_array(node.arguments[0]) == NO_ARRAY)
    return type.varlen ? visit_len(node.arguments[0], result)
                       : push_constant(size, result);
  const ArrayDesc& array = mChunk.arrays[shape_array(node, 0)];
  if (not is_array(node.arguments[0]) and
      (type.varlen or ((array.temporary or array.section) and
                       array.adjustable != 0))) {
    // the array must be there
    push_task(EK::CONVERT, nullptr, result);
    push_function(EK::FUNCTION, IF::LEN, result, 1);
    return push_array_text(node.arguments[0], false);
  }
  if (array.open)
    error("SIZEOF of the assumed-size array " + quoted(array.name));
  push_constant(Constant{}, WIDE);
  finish_bound(node, BOUND_SIZE);
  Operand count = pop_operand();
  if (count.kind == OK::CONSTANT and not type.varlen) {
    size.integer *= count.value.integer;
    return replace_constant(count, size, result);
  }
  if (type.varlen) emit_length(array.name, type);
  else emit_constant(size, WIDE);
  emit(Op::MUL_I);
  push_operand(WIDE, count.code, count.depth);
  convert_top(result);
}

// SIZE, LBOUND and UBOUND of a whole array, of a dimension or all
void Compiler::visit_bound(
    IF f,
    const Call& node,
    s::size_t count,
    FunType result)
{
  s::uint32_t what = f == IF::SIZE ? BOUND_SIZE
                   : f == IF::LBOUND ? BOUND_LOWER : BOUND_UPPER;
  const ArrayDesc& array = mChunk.arrays[shape_array(node, 0)];
  if (count < 2 and array.open)
    error("SIZE of the assumed-size array " + quoted(array.name) +
          " needs a dimension");
  // the values of an expression have subscripts from 1 on
  if (not is_array(node.arguments[0]))
    what = f == IF::LBOUND ? BOUND_ONE : BOUND_SIZE;
  if (count > 1) {
    if (first_array(node.arguments[1]) != NO_ARRAY)
      error("DIM argument of " + s::string(node.name) + " must be a scalar");
    if (what == BOUND_SIZE) what = BOUND_EXTENT;
  }
  push_task(EK::CONVERT, nullptr, result);
  push_task(EK::RANGE, nullptr, result);
  // of the section A(:, 1:N) the first extent is known without N
  if (mEvaluation != nullptr and count > 1) {
    auto k = constant_integer(node.arguments[1]);
    const ArrayDesc& shape = mChunk.arrays[shape_array(node, 0)];
    if (k and *k > 0 and static_cast<s::uint64_t>(*k) <= shape.dims.size() and
        shape.is_fixed(static_cast<s::size_t>(*k - 1)))
      return push_constant(Constant{.integer = bound_of(shape, what, *k)},
                           WIDE);
  }
  push_task(EK::BOUND, &node, WIDE, what);
  push_argument(count < 2 ? nullptr : node.arguments[1], WIDE);
  shape_array(node, 0, f != IF::LBOUND or not is_section(node.arguments[0]));
}

// SIZE, LBOUND or UBOUND, a BOUND_* value, of the dimension k, from 1, of the
// array, which has constant bounds there.
Int128 Compiler::bound_of(
    const ArrayDesc& array,
    s::uint32_t what,
    Int128 k)
{
  const ArrayDim& d = array.dims[static_cast<s::size_t>(k - 1)];
  bool empty = d.upper < d.lower;
  switch (what) {
  case BOUND_ONE: return 1;
  case BOUND_LOWER: return empty ? 1 : d.lower;
  case BOUND_UPPER: return empty ? 0 : d.upper;
  default: return empty ? 0 : Int128{d.upper} - d.lower + 1;
  }
}

void Compiler::finish_bound(const Call& node, s::uint32_t what) {
  s::uint32_t index = shape_array(node, 0);
  const ArrayDesc& array = mChunk.arrays[index];
  Operand dim = pop_operand();
  if (what == BOUND_CONTIGUOUS) {
    emit(Op::BOUND, {index, what});
    return push_operand(FunType(TY::LOGICAL), dim.code, dim.depth);
  }
  auto rank = static_cast<Int128>(array.dims.size());
  Int128 k = dim.value.integer;
  if (dim.kind == OK::CONSTANT and
      (k < (what == BOUND_SIZE ? 0 : 1) or k > rank))
    error(array_title(array) + " has no dimension " +
          s::to_string(static_cast<long long>(k)));
  if (dim.kind == OK::CONSTANT and k == rank and array.open and
      what != BOUND_LOWER)
    error("the last dimension of the assumed-size array " +
          quoted(array.name) + " has no upper bound");
  if (dim.kind == OK::CONSTANT and array.adjustable == 0) {
    auto extent = [](const ArrayDim& d) {
      return d.upper < d.lower ? 0 : Int128{d.upper} - d.lower + 1;
    };
    Constant value;
    if (k == 0) {
      // more than INT64_MAX is an error, whatever it is
      constexpr Int128 LIMIT = Int128{1} << 63;
      bool empty = s::ranges::any_of(array.dims, [](const ArrayDim& d) {
        return d.upper < d.lower;
      });
      value.integer = empty ? 0 : 1;
      for (const ArrayDim& d : array.dims)
        value.integer = s::min(value.integer * s::min(extent(d), LIMIT),
                               LIMIT);
    } else {
      value.integer = bound_of(array, what, k);
    }
    return replace_constant(dim, value, WIDE);
  }
  if (not array.temporary and not array.section) need_bounds(array);
  // only the VM can tell that a dimension is 0
  if (what == BOUND_EXTENT and dim.kind == OK::CONSTANT) what = BOUND_SIZE;
  emit(Op::BOUND, {index, what});
  push_operand(WIDE, dim.code, dim.depth);
}

// ------------------------------------------------------------------
// TRANSFER
// ------------------------------------------------------------------

// MOLD is not evaluated: the native takes the size of its type, negative for
// a REAL one.
void Compiler::visit_out_of_range(
    const Call& node,
    s::size_t count,
    FunType result)
{
  const s::vector<ASTNode*>& args = node.arguments;
  FunType value = type_of(args[0]);
  FunType mold = type_of(args[1]);
  if (first_array(args[1]) != NO_ARRAY)
    error("argument 2 of OUT_OF_RANGE must be a scalar");
  bool to_integer = mold.type == TY::INTEGER;
  // gfortran: "'round' argument of 'out_of_range' intrinsic at (1) shall
  // appear only if 'x' is of type REAL and 'mold' is of type INTEGER"
  if (count > 2 and (value.type == TY::INTEGER or not to_integer))
    error("argument 3 of OUT_OF_RANGE is only for a REAL value and an INTEGER "
          "type");
  auto size = static_cast<s::int64_t>(mold.size);
  push_task(EK::CONVERT, nullptr, result);
  push_function(EK::FUNCTION, IF::OUT_OF_RANGE, result, 3);
  push_argument(count > 2 ? args[2] : nullptr, FunType(TY::LOGICAL));
  push_task(EK::DEFAULT, nullptr, WIDE,
            static_cast<s::size_t>(to_integer ? size : -size));
  push_argument(args[0], value.type == TY::INTEGER ? WIDE
                                                   : FunType(TY::DOUBLE));
}

// The top operand, if it is a constant, fits type as the parser checks it.
void Compiler::check_range(FunType type) const {
  const Operand& top = mOperands.back();
  if (top.kind != OK::CONSTANT) return;
  FunType part = type.type == TY::COMPLEX ? real_of_size(type.size / 2) : type;
  bool fits = type.type == TY::INTEGER
      ? top.value.integer ==
            wrap_int(static_cast<s::int64_t>(top.value.integer), type.size)
      : not s::isinf(top.value.re) and not s::isinf(top.value.im);
  if (not fits)
    bad_constant(type.type == TY::INTEGER
                     ? range_error(type.size)
                     : "constant expression exceeds the range of " +
                           type_text(part));
}

void Compiler::visit_transfer(const Call& node, FunType result) {
  FunType from = type_of(node.arguments[0]);
  auto fits = [](FunType type) {
    return is_numeric(type.type) or type.type == TY::LOGICAL or
           type.type == TY::CHARACTER;
  };
  if (not fits(from) or not fits(result))
    unsupported("this form of 'TRANSFER'");
  push_task(EK::TRANSFER, &node, result);
  if (first_array(node.arguments[0]) != NO_ARRAY)
    push_array_text(node.arguments[0]);
  else
    push_task(EK::VISIT, node.arguments[0]);
  // the length of the result
  if (result.type == TY::CHARACTER) visit_len(node.arguments[1], WIDE);
}

void Compiler::finish_transfer(FunType type) {
  if (type.type != TY::CHARACTER) check_type(type);
  Operand from = mOperands.back();
  bool text = from.type.type == TY::CHARACTER;
  if (type.type == TY::CHARACTER) return finish_text_transfer(type);
  if (from.kind == OK::CONSTANT) {
    s::string bytes;
    if (text) bytes = constant_text(from.value);
    else append_value(bytes, from.value, from.type);
    bytes.resize(s::max(bytes.size(), type.size));
    pop_operand();
    return replace_constant(from, stored_value(bytes.data(), type), type);
  }
  if (not text and type.size <= from.type.size) {
    pop_operand();
    store_transfer(from.type);
    return push_loaded(Place{type, PK::FIXED, mTransferCell, NO_REF},
                       from.code, from.depth);
  }
  if (not text) text_of_transfer();
  push_constant(Constant{.integer = static_cast<Int128>(type.size)}, WIDE);
  // the address of the bytes and of the zero bytes after them
  finish_native(IF::TRANSFER, 2, WIDE);
  pop_operand();
  push_loaded(Place{type, PK::COMPUTED, 0, NO_REF}, from.code, from.depth);
}

// The operand before the top one is the length.
void Compiler::finish_text_transfer(FunType type) {
  if (mOperands.back().type.type != TY::CHARACTER) text_of_transfer();
  finish_native(IF::TRANSFER, 2, type);
}

// Through storage: the top operand, a numeric or LOGICAL value, becomes a
// text of its bytes.
void Compiler::text_of_transfer() {
  Operand from = pop_operand();
  if (from.kind == OK::CONSTANT) {
    s::string bytes;
    append_value(bytes, from.value, from.type);
    Constant text;
    text.text = add_text(bytes);
    text.length = static_cast<s::uint32_t>(bytes.size());
    return replace_constant(from, text,
                            FunType(TY::CHARACTER, bytes.size()));
  }
  store_transfer(from.type);
  push_loaded(Place{FunType(TY::CHARACTER, from.type.size), PK::FIXED,
                    mTransferCell, NO_REF}, from.code, from.depth);
}

// The value on the stack goes to the cell for such values.
void Compiler::store_transfer(FunType type) {
  if (mTransferCell == NO_CELLS)
    mTransferCell = allocate("TRANSFER", FunType(TY::COMPLEX, 16), 16);
  emit_store(Place{type, PK::FIXED, mTransferCell, NO_REF});
}

// ------------------------------------------------------------------
// CALL of an intrinsic subroutine
// ------------------------------------------------------------------

// false when node calls no intrinsic one
bool Compiler::intrinsic_call(const Call& node) {
  s::string name = SymbolTable::key(node.name);
  auto sym = mUnit.symbols->find(name);
  if (mUnit.refs.contains(name) or (sym and sym->get().external) or
      not is_gnu_intrinsic_subroutine(name))
    return false;
  auto info = find_intrinsic_subroutine(name);
  // gfortran: "'from' argument of 'move_alloc' intrinsic at (1) must be
  // ALLOCATABLE", "Coarrays disabled at (1)"
  if (not info)
    error("the intrinsic subroutine " + quoted(name) + " is for ALLOCATABLE "
          "arrays or coarrays, which FORTRAN 77 does not have");
  check_subroutine_arguments(node, *info);
  const s::vector<ASTNode*>& args = node.arguments;
  FunType one = args.empty() ? FunType(TY::VOID) : type_of(args[0]);
  if (name == "EXIT") {
    if (args.empty()) push_constant(Constant{}, WIDE);
    else subroutine_argument(node, 0, WIDE);
    pop_operand();
    emit(Op::EXIT);
  } else if (name == "ABORT") {
    emit(Op::ABORT);
  } else if (name == "FLUSH") {
    // all units
    if (args.empty()) push_constant(Constant{.integer = -1}, WIDE);
    else subroutine_argument(node, 0, WIDE);
    pop_operand();
    emit(Op::FLUSH);
  } else if (name == "SRAND") {
    subroutine_argument(node, 0, FunType(TY::INTEGER));
    finish_native(IF::SRAND, 1, FunType(TY::VOID));
    pop_operand();
  } else if (name == "CPU_TIME" or name == "SECOND") {
    finish_native(IF::CPU_TIME, 0, one);
    store_result(node, 0, FunType(TY::REAL));
  } else if (name == "ETIME" or name == "DTIME") {
    s::size_t base = mTasks.size();
    check_time_argument(node);
    push_scatter(args[0]);
    push_ref_function(name == "ETIME" ? IF::ELAPSED : IF::DTIME,
                      FunType(TY::REAL), 0);
    push_task(EK::ARGUMENT, args[0]);
    run_tasks(base);
    store_result(node, 1, FunType(TY::REAL));
  } else if (name == "MVBITS") {
    FunType to = type_of(args[3]);
    for (s::size_t i = 0; i < 5; ++i)
      subroutine_argument(node, i, i == 0 or i == 3 ? to : WIDE);
    finish_native(IF::MVBITS, 5, to);
    store_result(node, 3, FunType(TY::INTEGER));
  } else if (name == "SYSTEM_CLOCK") {
    // milliseconds, or nanoseconds when all arguments have 8 bytes; there is
    // no clock for INTEGER*1 and *2 (libgfortran)
    s::size_t size = 8;
    for (const ASTNode* arg : args)
      if (arg != nullptr)
        size = s::min(size, type_of(arg).size);
    FunType clock(TY::INTEGER, size == 8 ? 8 : 4);
    for (s::size_t i = 0; i < args.size(); ++i) {
      if (args[i] == nullptr) continue;
      Constant what;
      if (size < 4) {
        if (i == 0) what.integer = type_of(args[0]).size == 1 ? -127 : -32767;
        push_constant(what, WIDE);
      } else {
        what.integer = static_cast<int>(i);
        push_constant(what, WIDE);
        finish_native(IF::SYSTEM_CLOCK, 1, clock);
      }
      store_result(node, i, type_of(args[i]));
    }
  } else {
    system_call(*intrinsic_function(name), node, *info);
  }
  return true;
}

// The arguments are those of info in number, type, and in what they are.
void Compiler::check_subroutine_arguments(
    const Call& node,
    const SubroutineInfo& info)
{
  s::span<const DummyInfo> dummies = info.arguments();
  const s::vector<ASTNode*>& args = node.arguments;
  if (args.size() > dummies.size())
    error("the intrinsic subroutine " + quoted(info.name) + " has " +
          (dummies.empty() ? "no" : s::to_string(dummies.size())) +
          (dummies.size() == 1 ? " argument" : " arguments"));
  for (s::size_t i = 0; i < dummies.size(); ++i) {
    if (i < args.size() and args[i] != nullptr)
      check_dummy_argument(node, i, dummies[i]);
    else if (not dummies[i].optional)
      error("the argument " + quoted(dummies[i].name) + " of " +
            quoted(info.name) + " is missing");
  }
}

void Compiler::check_dummy_argument(
    const Call& node,
    s::size_t i,
    const DummyInfo& dummy)
{
  const ASTNode* arg = node.arguments[i];
  s::string what = "argument " + s::to_string(i + 1) + " of " +
                   quoted(node.name);
  auto* var = dynamic_cast<const Var*>(arg);
  if (dummy.name == "HANDLER" and is_procedure_name(arg)) return use_polls();
  if (dynamic_cast<const AltReturn*>(arg) != nullptr)
    error(what + " must not be a label");
  if (is_boz(arg) or is_hollerith(arg) or not dummy.accepts(type_of(arg)))
    error(what + " must be " + dummy_text(dummy) +
          (is_boz(arg) or is_hollerith(arg)
               ? "" : ", not " + type_text(type_of(arg))));
  if (dummy.use != DU::VALUE and dummy.use != DU::INPUT and
      not may_define(arg))
    error(what + " must be a variable");
  if (dummy.any_shape) {
    if (is_array(arg) and mChunk.arrays[shape_array(node, i)].open)
      error("the assumed-size array " + quoted(var->name) + " as an "
            "argument of " + quoted(node.name));
    return;
  }
  if (dummy.elements == 0) {
    if (names_array(arg)) error(what + " must not be an array");
    return;
  }
  if (dummy.use == DU::INPUT ? rank_of(arg) == 0 : not names_array(arg))
    error(what + " must be an array");
  const ArrayDesc& array = mChunk.arrays[shape_array(node, i)];
  if (array.dims.size() != 1) error(what + " must have one dimension");
  // others: when the program runs (target_at)
  const ArrayDim& dim = array.dims[0];
  if (not array.assumed and array.adjustable == 0 and
      Int128{dim.upper} - dim.lower + 1 < dummy.elements)
    error(what + " must have at least " + s::to_string(dummy.elements) +
          " elements");
}

// A subroutine that uses the state of the program. Its last argument, if the
// native returns it, is stored here.
void Compiler::system_call(
    IF f,
    const Call& node,
    const SubroutineInfo& info)
{
  s::span<const DummyInfo> dummies = info.arguments();
  s::vector<const ASTNode*> args(node.arguments.begin(),
                                 node.arguments.end());
  args.resize(dummies.size());
  if (f == IF::RANDOM_SEED) {
    if (s::ranges::count(args, nullptr) + 1 < s::ssize(args))
      error("'RANDOM_SEED' has at most one argument");
    if (args[0] != nullptr) {
      push_constant(Constant{.integer = RandomState::SEED_SIZE}, WIDE);
      return store_result(node, 0, FunType(TY::INTEGER));
    }
  }
  s::size_t base = mTasks.size();
  for (s::size_t i = 0; i < dummies.size(); ++i)
    if (dummies[i].use == DU::VARIABLE or dummies[i].use == DU::INPUT)
      push_scatter(args[i]);
  auto values = s::ranges::count(dummies, DU::VALUE, &DummyInfo::use);
  push_ref_function(f, FunType(TY::VOID), static_cast<s::size_t>(values));
  s::optional<s::size_t> result;
  for (s::size_t i = dummies.size(); i-- > 0;) {
    const DummyInfo& dummy = dummies[i];
    FunType type = dummy.accepts(TEXT) ? TEXT
                 : dummy.accepts(FunType(TY::LOGICAL)) ? FunType(TY::LOGICAL)
                                                       : WIDE;
    if (dummy.use == DU::VARIABLE or dummy.use == DU::INPUT)
      push_target(args[i], dummy);
    else if (dummy.use == DU::RESULT) result = i;
    else if (args[i] != nullptr) push_argument(args[i], type);
    else push_task(EK::DEFAULT, nullptr, type,
                   static_cast<s::size_t>(dummy.missing));
  }
  run_tasks(base);
  FunType type = mOperands.back().type;
  if (result and args[*result] != nullptr)
    return store_result(node, *result, type);
  pop_operand();
  if (type.type != TY::VOID) emit(Op::DROP);
}

// Leaves argument i as an operand of the INTEGER type type.
void Compiler::subroutine_argument(
    const Call& node,
    s::size_t i,
    FunType type)
{
  if (type_of(node.arguments[i]).type != TY::INTEGER or
      type.type != TY::INTEGER)
    error("argument " + s::to_string(i + 1) + " of " + quoted(node.name) +
          " must be INTEGER");
  mOperands.push_back(compile_as(node.arguments[i], type));
}

// Stores the value on the stack in argument i, a variable of type's type.
void Compiler::store_result(const Call& node, s::size_t i, FunType type) {
  const ASTNode* variable = node.arguments[i];
  FunType to = type_of(variable);
  bool same = to.type == type.type or
              (type.type == TY::REAL and to.type == TY::DOUBLE);
  if (not may_define(variable) or names_array(variable) or not same)
    error("argument " + s::to_string(i + 1) + " of " + quoted(node.name) +
          " must be " + (type.type == TY::REAL ? "a REAL" : "an INTEGER") +
          " variable");
  convert_top(to);
  pop_operand();
  store(variable, to);
}

// ------------------------------------------------------------------
// an intrinsic function as an actual argument
// ------------------------------------------------------------------

// The unit that has the intrinsic name, a key, as its body, so that a dummy
// procedure is one unit like any other (ADR-050).
s::uint32_t Compiler::intrinsic_unit(
    s::string_view name,
    const IntrinsicInfo& info)
{
  if (auto it = mIntrinsicUnits.find(name); it != mIntrinsicUnits.end()) {
    note_callee(it->second);
    return it->second;
  }
  auto index = static_cast<s::uint32_t>(mChunk.units.size());
  s::vector<FunType> types = passed_types(name, info);
  auto refs = static_cast<s::uint32_t>(mChunk.refs.size());
  UnitDesc unit{s::string(name), intrinsic_result(info, types), 0, refs,
                static_cast<s::uint32_t>(types.size()), 0, index, refs, 0, 0,
                0, 0};
  for (s::size_t i = 0; i < types.size(); ++i)
    add_ref(s::string(1, "XY"[i]));
  s::string prefix = s::exchange(mUnitPrefix, unit.name + ".");
  unit.cell = allocate(name, unit.result, unit.result.size);
  mUnitPrefix = s::move(prefix);
  Source source{};
  source.name = mIntrinsicUnits.emplace(name, index).first->first;
  source.line = mLine;
  mChunk.units.push_back(s::move(unit));
  mSources.push_back(source);
  if (mSession != nullptr) mSession->callees.resize(mSources.size());
  note_callee(index);
  return index;
}

// The types of the arguments of an intrinsic that is passed: a generic name
// stands for one specific function, which is the REAL one but for MOD.
s::vector<FunType> Compiler::passed_types(
    s::string_view name,
    const IntrinsicInfo& info)
{
  s::vector<FunType> types;
  for (s::size_t i = 0; i < info.min_args; ++i)
    for (FunType type : {FunType(TY::REAL), FunType(TY::DOUBLE),
                         FunType(TY::INTEGER), FunType(TY::COMPLEX, 8),
                         FunType(TY::COMPLEX, 16), TEXT})
      if (intrinsic_accepts(info, type, i, info.min_args) and
          (name != "MOD" or type.type == TY::INTEGER)) {
        types.push_back(type);
        break;
      }
  return types;
}

void Compiler::compile_intrinsic_unit(s::size_t index) {
  const Source source = mSources[index];
  const UnitDesc unit = mChunk.units[index];
  s::string name(source.name);
  const IntrinsicInfo& info = find_intrinsic(name) ? *find_intrinsic(name)
                                                   : *find_gnu_intrinsic(name);
  s::vector<FunType> types = passed_types(name, info);
  mUnit = UnitState{};
  mUnit.index = index;
  mLine = source.line;
  mMaxDepth = 0;
  mChunk.units[index].entry = here();
  IF f = *intrinsic_function(name);
  for (s::size_t i = 0; i < types.size(); ++i) {
    push_loaded(Place{types[i], PK::REF, 0,
                      unit.refs + static_cast<s::uint32_t>(i)},
                mChunk.code.size(), mDepth);
    convert_top(native_argument(f, i, types[i], types[i]));
  }
  s::size_t taken = native_arguments(f, types.size());
  while (types.size() < taken) {
    types.emplace_back(TY::LOGICAL);
    push_constant(Constant{}, types.back());
  }
  finish_native(f, taken, unit.result);
  convert_top(unit.result);
  pop_operand();
  emit_store(Place{unit.result, PK::FIXED, unit.cell, NO_REF});
  emit(Op::RETURN);
  mChunk.stack_size += mMaxDepth;
}

} // namespace f77i
