#include <compiler.h>

#include <cassert>
#include <cctype>
#include <cmath>
#include <cstring>

#include <algorithm>
#include <bit>
#include <utility>

#include <arith.h>

namespace f77i {

namespace {

bool is_integral(FunType type) {
  return type.type == TY::INTEGER or type.type == TY::LOGICAL;
}

// The opcode of arithmetic operator op on operands of type type.
Op arithmetic_op(BOP op, FunType type) {
  static constexpr BOP OPS[] = {BOP::ADD, BOP::SUB, BOP::MUL, BOP::DIV,
                                BOP::POW};
  static constexpr Op I4[] = {Op::ADD_I4, Op::SUB_I4, Op::MUL_I4, Op::DIV_I,
                              Op::POW_I};
  static constexpr Op I[] = {Op::ADD_I, Op::SUB_I, Op::MUL_I, Op::DIV_I,
                             Op::POW_I};
  static constexpr Op R4[] = {Op::ADD_R4, Op::SUB_R4, Op::MUL_R4, Op::DIV_R4,
                              Op::POW_R4};
  static constexpr Op R8[] = {Op::ADD_R8, Op::SUB_R8, Op::MUL_R8, Op::DIV_R8,
                              Op::POW_R8};
  static constexpr Op C8[] = {Op::ADD_C8, Op::SUB_C8, Op::MUL_C8, Op::DIV_C8,
                              Op::POW_C8};
  static constexpr Op C16[] = {Op::ADD_C16, Op::SUB_C16, Op::MUL_C16,
                               Op::DIV_C16, Op::POW_C16};
  auto i = s::find(s::begin(OPS), s::end(OPS), op) - s::begin(OPS);
  switch (type.type) {
  case TY::INTEGER: return type.size == 4 ? I4[i] : I[i];
  case TY::REAL:    return R4[i];
  case TY::DOUBLE:  return R8[i];
  default:          return type.size == 8 ? C8[i] : C16[i];
  }
}

// The opcode of relational operator op on operands of type type; .EQV. and
// .NEQV. compare LOGICALs as INTEGERs.
Op comparison_op(BOP op, FunType type) {
  static constexpr BOP OPS[] = {BOP::EQ, BOP::NE, BOP::LT, BOP::LE, BOP::GT,
                                BOP::GE};
  if (op == BOP::EQV) op = BOP::EQ;
  if (op == BOP::NEQV) op = BOP::NE;
  auto offset = static_cast<s::uint32_t>(
      s::find(s::begin(OPS), s::end(OPS), op) - s::begin(OPS));
  Op first = Op::EQ_I;
  if (type.type == TY::REAL) first = Op::EQ_R4;
  else if (type.type == TY::DOUBLE) first = Op::EQ_R8;
  else if (type.type == TY::COMPLEX)
    first = type.size == 8 ? Op::EQ_C8 : Op::EQ_C16;
  return static_cast<Op>(static_cast<s::uint32_t>(first) + offset);
}
static_assert(static_cast<int>(Op::GE_I) == static_cast<int>(Op::EQ_I) + 5 and
              static_cast<int>(Op::GE_R4) ==
                  static_cast<int>(Op::EQ_R4) + 5 and
              static_cast<int>(Op::GE_R8) ==
                  static_cast<int>(Op::EQ_R8) + 5 and
              static_cast<int>(Op::NE_C8) ==
                  static_cast<int>(Op::EQ_C8) + 1 and
              static_cast<int>(Op::NE_C16) ==
                  static_cast<int>(Op::EQ_C16) + 1);

// The characters of a quoted constant ('it''s', 1_'A') or a Hollerith one.
s::string literal_text(s::string_view text) {
  if (s::isdigit(static_cast<unsigned char>(text.front())) and
      text.find('_') != 1)
    return s::string(text.substr(text.find_first_of("Hh") + 1));
  text.remove_prefix(text.find_first_of("'\""));
  s::string out;
  for (s::size_t i = 1; i + 1 < text.size(); ++i) {
    if (text[i] == text.front()) ++i;
    out += text[i];
  }
  return out;
}

// The GO TO of IF (L) GO TO 10, which is one conditional jump; nullptr for
// another IF.
const Goto* conditional_goto(const If& node) {
  if (node.conditions.size() != 1 or node.blocks.size() != 1 or
      node.blocks.front().stmts.size() != 1)
    return nullptr;
  auto* jump = dynamic_cast<const Goto*>(node.blocks.front().stmts.front());
  bool plain = jump != nullptr and jump->var == nullptr and
               jump->label == kInvalidLabel;
  return plain ? jump : nullptr;
}

} // namespace

Chunk Compiler::compile(const TransUnit& file) {
  try {
    return compile_file(file);
  } catch (const needs_polls&) {
    Compiler compiler(mMap);
    compiler.mPolls = true;
    return compiler.compile_file(file);
  }
}

Chunk Compiler::compile_file(const TransUnit& file) {
  collect_units(file);
  measure_areas(0);
  auto main = s::find_if(mFile.begin(), mFile.end(), [](const Source& unit) {
    return dynamic_cast<const Prog*>(unit.node) != nullptr;
  });
  if (main == mFile.end())
    throw compile_error("the file has no main program");
  add_unit(*main);
  // compiling a unit adds those it refers to
  for (s::size_t i = 0; i < mSources.size(); ++i)
    if (mSources[i].node == nullptr) compile_intrinsic_unit(i);
    else if (not mSources[i].entry) compile_unit(i);
  initialize_others();
  for (Area& area : mAreas)
    if (area.offset != NO_CELLS) store_area(area);
  s::ranges::sort(mChunk.labels, LabelTarget::before);
  return s::move(mChunk);
}

// ------------------------------------------------------------------
// code
// ------------------------------------------------------------------

// pops is given for the opcodes whose table entry says VARIES.
void Compiler::emit(
    Op op,
    s::initializer_list<s::uint32_t> operands,
    int pops)
{
  const OpInfo& info = op_info(op);
  assert(info.operands == VARIES or
         info.operands == static_cast<int>(operands.size()));
  append_word(static_cast<s::uint32_t>(op));
  for (s::uint32_t word : operands)
    append_word(word);
  auto popped = static_cast<s::size_t>(info.pops == VARIES ? pops
                                                           : info.pops);
  assert(mDepth >= popped);
  mDepth -= popped;
  push_slots(static_cast<s::size_t>(info.pushes));
}

s::size_t Compiler::emit_jump(
    Op op,
    s::initializer_list<s::uint32_t> before)
{
  append_word(static_cast<s::uint32_t>(op));
  for (s::uint32_t word : before)
    append_word(word);
  append_word(0);
  mDepth -= static_cast<s::size_t>(op_info(op).pops);
  return mChunk.code.size() - 1;
}

void Compiler::emit_value(Slot value, Op op) {
  auto [it, inserted] = mConstants.try_emplace(
      value, static_cast<s::uint32_t>(mChunk.constants.size()));
  if (inserted) {
    if (mChunk.constants.size() >= UINT32_MAX) error("too many constants");
    mChunk.constants.push_back(value);
  }
  emit(op, {it->second});
}

void Compiler::emit_constant(const Constant& value, FunType type) {
  switch (type.type) {
  case TY::INTEGER:
    need_range(value, type);
    emit_value(to_slot(wrap_int(static_cast<s::int64_t>(value.integer),
                                type.size)), Op::CONST_I);

  break; case TY::LOGICAL:
    emit_value(static_cast<Slot>(value.integer), Op::CONST_L);

  break; case TY::REAL:
    emit_value(to_slot(static_cast<float>(value.re)), Op::CONST_R4);

  break; case TY::DOUBLE:
    emit_value(to_slot(value.re), Op::CONST_R8);

  break; case TY::COMPLEX:
    if (type.size == 8) {
      emit_value(to_slot(Complex<float>{static_cast<float>(value.re),
                                        static_cast<float>(value.im)}),
                 Op::CONST_C8);
    } else {
      emit_value(to_slot(value.re), Op::CONST_R8);
      emit_value(to_slot(value.im), Op::CONST_R8);
    }

  break; default:
    emit(Op::CONST_S, {value.text, value.length});
  }
}

// Converts the value on top of the stack by the steps the opcodes offer;
// the real part of a COMPLEX value becomes a REAL or INTEGER one.
void Compiler::emit_conversion(FunType from, FunType to) {
  if (from.type == TY::COMPLEX and to.type != TY::COMPLEX) {
    emit(from.size == 8 ? Op::C8_TO_R4 : Op::C16_TO_R8);
    from = FunType(from.size == 8 ? TY::REAL : TY::DOUBLE);
  }
  if (to.type == TY::LOGICAL) {
    if (from.type == TY::INTEGER) emit(Op::I_TO_L);
    return;
  }
  if (to.type == TY::INTEGER) {
    s::size_t size = from.size;
    if (not is_integral(from)) {
      size = to.size == 8 ? 8 : 4;
      if (from.type == TY::REAL)
        emit(size == 8 ? Op::R4_TO_I8 : Op::R4_TO_I4);
      else
        emit(size == 8 ? Op::R8_TO_I8 : Op::R8_TO_I4);
    }
    if (from.type != TY::LOGICAL and to.size < size)
      emit(to.size == 1 ? Op::SEXT_1 : to.size == 2 ? Op::SEXT_2
                                                    : Op::SEXT_4);
    return;
  }
  if (from.type == TY::COMPLEX) {
    if (from.size != to.size)
      emit(from.size == 8 ? Op::C8_TO_C16 : Op::C16_TO_C8);
    return;
  }
  bool single = to.type == TY::REAL or
                (to.type == TY::COMPLEX and to.size == 8);
  if (is_integral(from)) emit(single ? Op::I_TO_R4 : Op::I_TO_R8);
  else if (single and from.type == TY::DOUBLE) emit(Op::R8_TO_R4);
  else if (not single and from.type == TY::REAL) emit(Op::R4_TO_R8);
  if (to.type != TY::COMPLEX) return;
  if (single) emit(Op::R4_TO_C8);
  else emit_value(to_slot(0.0), Op::CONST_R8);
}

// The length of the CHARACTER name.
void Compiler::emit_length(s::string_view name, FunType type) {
  if (type.varlen) need_value();
  if (type.varlen) return emit(Op::LENGTH, {length_ref(SymbolTable::key(name),
                                                       type)});
  check_type(type);
  emit_value(type.size, Op::CONST_I);
}

void Compiler::emit_load(const Place& place) {
  FunType type = place.type;
  if (type.type == TY::CHARACTER) {
    auto length = static_cast<s::uint32_t>(type.size);
    if (place.kind == PK::FIXED) emit(Op::REF_S, {place.offset, length});
    else if (place.kind == PK::REF) emit(Op::REFA_S, {place.ref});
    else if (type.varlen) emit(Op::REFAX_S, {place.ref});
    else emit(Op::REFX_S, {length});
    return;
  }
  // by how: at a fixed offset, computed, through a ref
  static constexpr Op OPS[][3] = {
    {Op::LOAD_I1, Op::LOADX_I1, Op::LOADA_I1},
    {Op::LOAD_I2, Op::LOADX_I2, Op::LOADA_I2},
    {Op::LOAD_I4, Op::LOADX_I4, Op::LOADA_I4},
    {Op::LOAD_R4, Op::LOADX_R4, Op::LOADA_R4},
    {Op::LOAD_8, Op::LOADX_8, Op::LOADA_8},
    {Op::LOAD_16, Op::LOADX_16, Op::LOADA_16},
  };
  int size = s::countr_zero(type.size);
  int i = size < 2 or (size == 2 and is_integral(type)) ? size : size + 1;
  emit_at(OPS[i], place);
}

void Compiler::emit_store(const Place& place) {
  static constexpr Op OPS[][3] = {
    {Op::STORE_1, Op::STOREX_1, Op::STOREA_1},
    {Op::STORE_2, Op::STOREX_2, Op::STOREA_2},
    {Op::STORE_4, Op::STOREX_4, Op::STOREA_4},
    {Op::STORE_8, Op::STOREX_8, Op::STOREA_8},
    {Op::STORE_16, Op::STOREX_16, Op::STOREA_16},
  };
  emit_at(OPS[s::countr_zero(place.type.size)], place);
}

s::uint32_t Compiler::add_text(s::string_view text) {
  if (text.size() > UINT32_MAX - mChunk.text.size())
    error("the program's character constants are too long");
  auto offset = static_cast<s::uint32_t>(mChunk.text.size());
  mChunk.text += text;
  return offset;
}

// ------------------------------------------------------------------
// storage
// ------------------------------------------------------------------

void Compiler::check_type(FunType type) const {
  bool ok = false;
  switch (type.type) {
  case TY::INTEGER: case TY::LOGICAL:
    ok = type.size <= 8;

  break; case TY::REAL: case TY::DOUBLE:
    ok = type.size == default_size(type.type);

  break; case TY::COMPLEX:
    ok = type.size <= 16;

  break; case TY::CHARACTER:
    if (not type.varlen and type.size >= NO_LENGTH)
      error("the CHARACTER length " + s::to_string(type.size) +
            " is too large");
    ok = true;

  break; default:
    unsupported("an operand whose type is not known");
  }
  if (not ok) unsupported("the type " + type_text(type));
}

s::uint32_t Compiler::allocate(
    s::string_view name,
    FunType type,
    s::uint64_t size)
{
  s::uint64_t align = storage_alignment(type);
  s::uint64_t offset = (mChunk.storage_size + align - 1) / align * align;
  if (offset > mStorageLimit or size > mStorageLimit - offset)
    error("the storage of " + quoted(name) + " exceeds the limit of " +
          s::to_string(mStorageLimit) + " bytes for a program");
  mChunk.storage_size = offset + size;
  mChunk.variables.push_back(
      Variable{mUnitPrefix + s::string(name), size, type,
               static_cast<s::uint32_t>(offset)});
  return static_cast<s::uint32_t>(offset);
}

// The storage of a variable or array, allocated at its first use, or its ref.
// type is the variable's; an array's symbol has it as well.
const Compiler::Cell& Compiler::cell(s::string_view name, FunType type) {
  if (not SymbolTable::is_key(name)) return cell(SymbolTable::key(name), type);
  if (auto it = mFunctionCells.find(name); it != mFunctionCells.end())
    return it->second;
  if (auto it = mUnit.cells.find(name); it != mUnit.cells.end())
    return it->second;
  check_type(type);
  if (mEvaluation == nullptr) place_inquired(name);
  if (in_main()) mSession->undo.cells.emplace_back(name);
  return mUnit.cells.emplace(name, new_cell(name, type)).first->second;
}

Compiler::Cell Compiler::new_cell(s::string_view name, FunType type) {
  if (mEvaluation != nullptr) return inquired_cell(name, type);
  auto sym = mUnit.symbols->find(name);
  bool array = sym and sym->get().is_array();
  if (array and sym->get().is_param())
    return constant_cell(name, *sym->get().param);
  Cell cell{type, 0, static_cast<s::uint32_t>(type.size), SCALAR, NO_REF};
  auto ref = mUnit.refs.find(name);
  bool automatic = ref == mUnit.refs.end() and
                   (type.varlen or
                    (array and not s::all_of(sym->get().dims->begin(),
                                             sym->get().dims->end(),
                                             [this](const ASTNode* bound) {
                                               return is_constant(bound);
                                             })));
  if (type.type == TY::CHARACTER and
      (automatic or ref != mUnit.refs.end())) {
    cell.ref = length_ref(name, type);
  } else if (automatic) {
    cell.ref = add_ref(name);
  } else if (ref != mUnit.refs.end()) {
    cell.ref = ref->second;
  } else if (mUnit.results.contains(name)) {
    cell.offset = mChunk.units[mUnit.index].cell;
    return cell;
  }
  if (cell.ref != NO_REF) {
    if (array) {
      ArrayDesc desc = ref_array(name, type, *sym->get().dims, cell.ref);
      desc.automatic = automatic;
      cell.array = add_array(s::move(desc));
      add_step(EN::ARRAY, name, type, cell.array);
    } else if (automatic) {
      add_step(EN::TEXT, name, type, cell.ref);
    }
    return cell;
  }
  s::optional<ArrayDesc> desc;
  if (array) desc = array_shape(name, type, *sym->get().dims);
  if (s::optional<Member> member = area_member(name);
      member and member->area != NO_AREA) {
    cell.offset = area_offset(member->area) + member->offset;
    cell.extent = static_cast<s::uint32_t>(
        mUnit.area_sizes.at(member->area) - member->offset);
  } else {
    if (desc) cell.extent = desc->extent;
    if (not member) cell.offset = allocate(name, type, cell.extent);
  }
  if (desc) {
    desc->base = cell.offset;
    desc->extent = cell.extent;
    cell.array = add_array(s::move(*desc));
  }
  return cell;
}

// An array with constant bounds, not placed yet.
ArrayDesc Compiler::array_shape(
    s::string_view name,
    FunType type,
    const s::vector<ASTNode*>& dims)
{
  ArrayDesc desc{SymbolTable::key(name), {}, 1, type, 0, 0, NO_REF, 0, false,
                 false, false};
  for (const ASTNode* node : dims) {
    auto* bound = static_cast<const Bound*>(node);
    Int128 lower = bound->lower == nullptr ? 1
                                           : bound_value(bound->lower, name);
    Int128 upper = bound_value(bound->upper, name);
    if (lower != static_cast<s::int64_t>(lower) or
        upper != static_cast<s::int64_t>(upper))
      error("a bound of the array " + quoted(name) + " is out of range");
    desc.dims.push_back(ArrayDim{static_cast<s::int64_t>(lower),
                                 static_cast<s::int64_t>(upper), 0, 0});
    if (upper < lower) desc.count = 0;
  }
  s::uint64_t stride = type.size;
  for (ArrayDim& dim : desc.dims) {
    dim.stride = stride;
    // a zero extent makes the array empty whatever the others are
    Int128 extent = desc.count == 0 ? 0 : Int128{dim.upper} - dim.lower + 1;
    if (extent > MAX_STORAGE or
        __builtin_mul_overflow(stride, static_cast<s::uint64_t>(extent),
                               &stride) or
        stride > MAX_STORAGE)
      error("the storage of " + quoted(name) + " exceeds the limit of " +
            s::to_string(MAX_STORAGE) + " bytes for a program");
    dim.extent = dim.upper < dim.lower ? 0
        : static_cast<s::uint64_t>(dim.upper) -
              static_cast<s::uint64_t>(dim.lower) + 1;
    desc.count *= static_cast<s::uint64_t>(extent);
  }
  desc.extent = static_cast<s::uint32_t>(stride);
  return desc;
}

// An array a ref stands for: its extents and strides are computed on entry to
// the unit, bounds that are not constant too.
ArrayDesc Compiler::ref_array(
    s::string_view name,
    FunType type,
    const s::vector<ASTNode*>& dims,
    s::uint32_t ref)
{
  ArrayDesc desc{SymbolTable::key(name), {}, 0, type, 0, 0, ref, 0, false,
                 false, false};
  for (const ASTNode* node : dims) {
    auto* bound = static_cast<const Bound*>(node);
    ArrayDim dim{1, INT64_MAX, 0, 0};
    desc.open = dynamic_cast<const Star*>(bound->upper) != nullptr;
    desc.assumed = desc.open;
    if (not is_constant(bound)) {
      desc.adjustable |= 1U << desc.dims.size();
    } else {
      auto value = [&](const ASTNode* expr) {
        Int128 v = bound_value(expr, desc.name);
        if (v != static_cast<s::int64_t>(v))
          error("a bound of the array " + quoted(desc.name) +
                " is out of range");
        return static_cast<s::int64_t>(v);
      };
      if (bound->lower != nullptr) dim.lower = value(bound->lower);
      if (not desc.assumed) dim.upper = value(bound->upper);
    }
    desc.dims.push_back(dim);
  }
  const ArrayDim& last = desc.dims.back();
  if (last.lower == 1 and last.upper == 1 and
      mUnit.refs.contains(desc.name))
    desc.assumed = true;
  return desc;
}

// Places the arrays whose shape the bounds of the array name, a key, ask for
// (SIZE(A)), before it: a chain of them would recurse from cell to cell.
void Compiler::place_inquired(s::string_view name) {
  auto dims = [this](s::string_view key) {
    auto sym = mUnit.symbols->find(key);
    return sym and sym->get().is_array() ? &*sym->get().dims : nullptr;
  };
  if (dims(name) == nullptr) return;
  s::vector<s::string> waiting{s::string(name)};
  uset<s::string> open;
  while (not waiting.empty()) {
    s::string key = waiting.back();
    if (mUnit.cells.contains(key) or not open.insert(key).second) {
      waiting.pop_back();
      if (not waiting.empty()) cell(key, mUnit.symbols->type_of(key));
      continue;
    }
    s::vector<const ASTNode*> nodes;
    for (const ASTNode* node : *dims(key)) {
      auto* bound = static_cast<const Bound*>(node);
      nodes.push_back(bound->lower);
      nodes.push_back(bound->upper);
    }
    while (not nodes.empty()) {
      const ASTNode* node = nodes.back();
      nodes.pop_back();
      s::vector<const ASTNode*> parts = operands(node);
      nodes.insert(nodes.end(), parts.begin(), parts.end());
      auto* call = dynamic_cast<const Call*>(node);
      if (call == nullptr or call->known != nullptr or
          not is_shape_inquiry(call->name))
        continue;
      for (const Var* var : arrays_in(call->arguments[0])) {
        s::string inquired = SymbolTable::key(var->name);
        if (mUnit.cells.contains(inquired)) continue;
        if (open.contains(inquired))
          error("the declaration of " + quoted(inquired) +
                " depends on itself");
        waiting.push_back(s::move(inquired));
      }
    }
  }
}

// The arrays that are named without subscripts in node.
s::vector<const Var*> Compiler::arrays_in(const ASTNode* node) const {
  s::vector<const Var*> arrays;
  s::vector<const ASTNode*> nodes{node};
  while (not nodes.empty()) {
    const ASTNode* next = nodes.back();
    nodes.pop_back();
    if (is_array(next)) arrays.push_back(static_cast<const Var*>(next));
    s::vector<const ASTNode*> parts = operands(next);
    nodes.insert(nodes.end(), parts.begin(), parts.end());
  }
  return arrays;
}

// Whether the shape of node is not that of the arrays named in it: there is
// a section, a function whose value is an array or an array constructor.
bool Compiler::makes_shape(const ASTNode* node) {
  s::vector<const ASTNode*> nodes{node};
  while (not nodes.empty()) {
    const ASTNode* next = nodes.back();
    nodes.pop_back();
    if (is_section(next) or array_function(next) or
        (next != nullptr and next->is_constructor()))
      return true;
    s::vector<const ASTNode*> parts = operands(next);
    nodes.insert(nodes.end(), parts.begin(), parts.end());
  }
  return false;
}

// Whether a bound has the same value on every entry to the unit: it names no
// variable, but for inquiries that do not depend on its value. An assumed
// one counts as constant. The parser has found the value of a function of
// arrays if it is constant, unless they get their shape after it.
bool Compiler::is_constant(const ASTNode* bound) {
  auto* b = static_cast<const Bound*>(bound);
  if (mEvaluation != nullptr)
    return mEvaluation->env.bound(b->lower) and
           (dynamic_cast<const Star*>(b->upper) != nullptr or
            mEvaluation->env.bound(b->upper));
  s::vector<const ASTNode*> nodes{b->lower, b->upper};
  while (not nodes.empty()) {
    const ASTNode* node = nodes.back();
    nodes.pop_back();
    if (auto* call = dynamic_cast<const Call*>(node);
        call != nullptr and call->known == nullptr) {
      auto info = intrinsic(call->name);
      if (info and info->get().inquiry) {
        FunType type = node_type(call->arguments[0]);
        if (type.varlen) return false;
        nodes.insert(nodes.end(), call->arguments.begin() + 1,
                     call->arguments.end());
        bool shape = is_shape_inquiry(call->name) or
                     same_name(call->name, "SHAPE");
        if (not shape and not same_name(call->name, "IS_CONTIGUOUS")) continue;
        if (makes_shape(call->arguments[0])) return false;
        if (not shape) continue;
        for (const Var* var : arrays_in(call->arguments[0])) {
          // placed before by place_inquired
          const Cell& cell = mUnit.cells.at(SymbolTable::key(var->name));
          const ArrayDesc& array = mChunk.arrays[cell.array];
          if (array.adjustable != 0 or array.open) return false;
        }
        continue;
      }
      if (info and not array_dummies(call->name).empty() and
          not arrays_in(call).empty())
        return false;
    }
    if (auto* v = dynamic_cast<const Var*>(node)) {
      auto sym = mUnit.symbols->find(v->name);
      if (not sym or not sym->get().is_param()) return false;
    }
    if (auto* element = dynamic_cast<const Indexing*>(node);
        element != nullptr and not element->constant)
      return false;
    s::vector<const ASTNode*> parts = operands(node);
    nodes.insert(nodes.end(), parts.begin(), parts.end());
  }
  return true;
}

Int128 Compiler::bound_value(const ASTNode* bound, s::string_view array) {
  // is_constant found it
  if (mEvaluation != nullptr) return *mEvaluation->env.bound(bound);
  Operand value = compile_expr(bound);
  if (value.kind != OK::CONSTANT or value.type.type != TY::INTEGER)
    unsupported("a bound of the array " + quoted(array) +
                " that is not a constant");
  drop(value);
  return value.value.integer;
}

// ------------------------------------------------------------------
// expressions
// ------------------------------------------------------------------

// Emits the code that leaves the value of node on the stack.
Compiler::Operand Compiler::compile_expr(const ASTNode* node) {
  s::size_t base = mTasks.size();
  push_task(EK::VISIT, node);
  run_tasks(base);
  return pop_operand();
}

void Compiler::run_tasks(s::size_t base) {
  while (mTasks.size() > base) {
    ExprTask task = mTasks.back();
    mTasks.pop_back();
    switch (task.kind) {
    case EK::VISIT:
      visit(task.node);

    break; case EK::CONVERT:
      convert_top(task.type);

    break; case EK::BINARY:
      finish_binary(static_cast<const BinaryOp&>(*task.node));

    break; case EK::UNARY:
      finish_unary(static_cast<const UnaryOp&>(*task.node));

    // the left operand of .AND. or .OR. may decide the result
    break; case EK::DECIDE:
      mDecisions.push_back(emit_jump(
          static_cast<const BinaryOp*>(task.node)->op == BOP::AND ? Op::AND
                                                                  : Op::OR));

    break; case EK::LOGICAL:
      finish_logical(static_cast<const BinaryOp&>(*task.node));

    break; case EK::CONCAT:
      finish_concat(task.count);

    break; case EK::ELEMENT: {
      auto& element = static_cast<const Indexing&>(*task.node);
      const Operand& first =
          mOperands[mOperands.size() - element.indexes->indexes.size()];
      s::size_t code = first.code;
      s::size_t depth = first.depth;
      if (not element.constant or not constant_element(element))
        push_loaded(element_place(element), code, depth);
    }

    break; case EK::SUBSTR:
      finish_substring(static_cast<const Substring&>(*task.node));

    break; case EK::ARGUMENT:
      argument(task.node);

    break; case EK::ARG_ELEMENT:
      element_argument(static_cast<const Indexing&>(*task.node));

    break; case EK::ARG_SUBSTR:
      substring_argument(static_cast<const Substring&>(*task.node));

    // the value of the substring a Ref stands for; its operand is there
    break; case EK::REF_TEXT:
      emit(Op::REF_TEXT);

    break; case EK::ARG_VALUE:
      value_argument();

    break; case EK::HANDLER: {
      s::size_t code = mChunk.code.size();
      s::size_t depth = mDepth;
      variable_argument(static_cast<const Var&>(*task.node));
      emit(Op::HANDLER);
      push_operand(FunType(TY::INTEGER, 8), code, depth);
    }

    break; case EK::CALL:
      finish_call(static_cast<const Call&>(*task.node));

    break; case EK::CALL_FUNCTION:
      finish_function(static_cast<const Call&>(*task.node));

    break; case EK::FUNCTION:
      finish_native(task.function, task.count, task.type);

    break; case EK::EXTREME:
      finish_extreme(task.function, task.node, task.type);

    break; case EK::REF_FUNCTION:
      finish_ref_function(task.function, task.count, task.type);

    break; case EK::TARGET:
      finish_target(task.node, task.count);

    break; case EK::DEFAULT: {
      Constant value;
      value.integer = task.count;
      push_constant(value, task.type);
    }

    break; case EK::BOZ:
      boz_argument(static_cast<const Lit&>(*task.node), task.type);

    break; case EK::COMPLEX:
      finish_complex(task.type);

    break; case EK::BOUND:
      finish_bound(static_cast<const Call&>(*task.node),
                   static_cast<s::uint32_t>(task.count));

    break; case EK::TRANSFER:
      finish_transfer(task.type);

    break; case EK::RANGE:
      check_range(task.type);

    break; case EK::MAKE_ARRAY:
      make_array(task);

    break; case EK::SHARED:
      share_operand(task.node);

    break; case EK::WHEN:
      finish_when();

    break; case EK::LOOP:
      begin_loop();

    break; case EK::SELECT:
      finish_select();

    break; case EK::EQUAL:
      finish_equal();

    break; case EK::STORE:
      store_element();

    break; case EK::ARRAY_DATA:
      array_data(static_cast<s::uint32_t>(task.count));

    break; case EK::ARRAY_REF:
      emit(Op::ARG_REF, {mChunk.arrays[task.count].ref});

    break; case EK::REDUCE:
      finish_reduction(task);

    break; case EK::ARRAY_TEXT: {
      s::size_t code = mChunk.code.size();
      s::size_t depth = mDepth;
      auto index = static_cast<s::uint32_t>(task.count);
      array_data(index);
      if (mChunk.arrays[index].type.type != TY::CHARACTER)
        emit_value(mChunk.arrays[index].type.size, Op::CONST_I);
      emit(Op::MUL_I);
      push_operand(FunType(TY::CHARACTER, VT::VARLEN), code, depth);
    }

    break; case EK::ARRAY_LENGTH: {
      s::size_t code = mChunk.code.size();
      s::size_t depth = mDepth;
      emit(Op::LENGTH, {mChunk.arrays[task.count].ref});
      push_operand(FunType(TY::INTEGER, 8), code, depth);
    }

    break; case EK::PRODUCE:
      if (is_section(task.node)) {
        push_section_place(task.node);
        push_section(task.node);
      } else if (task.node->is_constructor()) {
        push_constructor(constructor_of(task.node));
      } else {
        visit_product(static_cast<const Call&>(*task.node));
      }

    break; case EK::PRODUCED:
      finish_product(static_cast<const Call&>(*task.node));

    break; case EK::SECTION:
      finish_section(task.node);

    break; case EK::SECTION_AT:
      finish_section_place(task.node);

    break; case EK::GATHER:
      emit(Op::GATHER, {static_cast<s::uint32_t>(task.count),
                        task.type.type == TY::VOID ? 0U : 1U});
      mTemps = true;

    break; case EK::SCATTER:
      emit(Op::SCATTER, {static_cast<s::uint32_t>(task.count)});

    break; case EK::BUILD:
      begin_build(constructor_of(task.node));

    break; case EK::ITEM:
      append_item(task.node);

    break; case EK::APPEND:
      append_scalar();

    break; case EK::APPEND_ARRAY:
      append_array(static_cast<s::uint32_t>(task.count));

    break; case EK::BUILT:
      finish_build();

    break; case EK::TRIPS:
      open_trips(static_cast<const ImpliedDo&>(*task.node));

    break; case EK::NEXT_TRIP:
      close_trips(static_cast<const ImpliedDo&>(*task.node));

    break; default:
      assert(false); // should never get here
    }
  }
}

// The value at place as an operand whose code starts at code; a computed
// place's offset is on the stack.
void Compiler::push_loaded(
    const Place& place,
    s::size_t code,
    s::size_t depth)
{
  emit_load(place);
  push_operand(place.type, code, depth);
  if (place.type.type == TY::CHARACTER and place.kind == PK::FIXED) {
    Operand& top = mOperands.back();
    top.kind = OK::STORED;
    top.value.text = place.offset;
    top.value.length = static_cast<s::uint32_t>(place.type.size);
  }
}

void Compiler::visit(const ASTNode* node) {
  if (not mElements.empty() and visit_element(node)) return;
  if (auto* n = dynamic_cast<const BinaryOp*>(node)) return visit_binary(*n);
  if (auto* n = dynamic_cast<const Var*>(node)) return visit_variable(*n);
  if (auto* n = dynamic_cast<const Lit*>(node)) return visit_literal(*n);
  if (auto* n = dynamic_cast<const Indexing*>(node)) {
    if (has_triplet(*n) or has_vectors(n)) no_scalar(n);
    if (not n->constant) need_value();
    push_task(EK::ELEMENT, n);
    return push_subscripts(*n);
  }
  if (auto* n = dynamic_cast<const UnaryOp*>(node)) {
    check_operand(*n);
    if (n->op != UOP::POS and n->op != UOP::PAREN) push_task(EK::UNARY, n);
    return push_task(EK::VISIT, n->expr);
  }
  if (auto* n = dynamic_cast<const Substring*>(node)) {
    if (is_section(n)) no_scalar(n);
    return visit_substring(*n);
  }
  if (auto* n = dynamic_cast<const Call*>(node)) return visit_call(*n);
  if (node->is_constructor())
    error("an array constructor where a scalar is needed");
  unsupported("this kind of expression");
}

void Compiler::no_scalar(const ASTNode* section) {
  error(array_text(mChunk.arrays[product_array(section)]) +
        " where a scalar is needed");
}

void Compiler::visit_binary(const BinaryOp& node) {
  FunType left = type_of(node.left);
  FunType right = type_of(node.right);
  check_operands(node.op, left, right);
  switch (node.op) {
  case BOP::CAT:
    visit_concat(node);

  break; case BOP::AND: case BOP::OR:
    push_task(EK::LOGICAL, &node);
    push_task(EK::VISIT, node.right);
    push_task(EK::DECIDE, &node);
    push_task(EK::VISIT, node.left);

  break; default: {
    push_task(EK::BINARY, &node);
    // the common type of the operands; an INTEGER exponent is not
    // converted
    FunType common = is_relational(node.op) ? arith_type(left, right)
                                            : type_of(&node);
    bool convert = is_numeric(common.type);
    if (convert and
        not (node.op == BOP::POW and right.type == TY::INTEGER))
      push_visit_as(node.right, common);
    else
      push_task(EK::VISIT, node.right);
    if (convert) push_visit_as(node.left, common);
    else push_task(EK::VISIT, node.left);
  }
  }
}

// A//B//C is one operation on all operands, so a long chain copies each
// character once.
void Compiler::visit_concat(const BinaryOp& node) {
  s::size_t slot = mTasks.size();
  push_task(EK::CONCAT, &node);
  const ASTNode* left = &node;
  while (auto* cat = dynamic_cast<const BinaryOp*>(left)) {
    if (cat->op != BOP::CAT or is_shared(cat)) break;
    check_operands(BOP::CAT, type_of(cat->left), type_of(cat->right));
    push_task(EK::VISIT, cat->right);
    left = cat->left;
  }
  push_task(EK::VISIT, left);
  mTasks[slot].count = mTasks.size() - slot - 1;
}

// The value of a constant; the characters of a text are added to
// Chunk::text.
Compiler::Operand Compiler::literal(const Lit& node) {
  check_type(node.type);
  FunType type = node.type;
  Constant value;
  switch (type.type) {
  case TY::INTEGER: {
    s::optional<Int128> integer = integer_constant(node.value);
    if (not integer)
      error("the constant " + s::string(node.value) + " is too large");
    value.integer = *integer;
  }

  break; case TY::REAL: case TY::DOUBLE:
    value.re = real_constant(node.value, node.type.size);

  break; case TY::COMPLEX:
    value = complex_constant(node.value, node.type.size / 2);

  break; case TY::LOGICAL:
    value.integer = same_name(node.value.substr(0, 2), ".T") ? 1 : 0;

  break; default: {
    s::string text = literal_text(node.value);
    value.text = add_text(text);
    value.length = static_cast<s::uint32_t>(text.size());
    type = FunType(TY::CHARACTER, text.size());
  }
  }
  return Operand{value, type, mChunk.code.size(), mDepth, OK::CONSTANT,
                 is_hollerith(&node)};
}

// (re,im) with parts of part bytes. gfortran rounds each part to its own
// kind first: the 0.1 of (0.1,1D0) is a REAL*4 value.
Constant Compiler::complex_constant(s::string_view text, s::size_t part) {
  text = text.substr(1, text.size() - 2);
  s::size_t comma = text.find(',');
  Constant value;
  value.re = complex_part(text.substr(0, comma), part);
  value.im = complex_part(text.substr(comma + 1), part);
  return value;
}

double Compiler::complex_part(s::string_view text, s::size_t size) {
  double sign = text.find('-') < text.find_first_of("0123456789.") ? -1 : 1;
  s::size_t start = text.find_first_of("0123456789.");
  text.remove_prefix(start);
  s::size_t suffix = text.find('_');
  s::string_view number = text.substr(0, suffix);
  if (number.find_first_of(".eEdD") == s::string_view::npos) {
    s::optional<Int128> integer = integer_constant(number);
    if (not integer) error("a complex constant is too large");
    return sign * (size == 4
                       ? static_cast<double>(static_cast<float>(*integer))
                       : static_cast<double>(*integer));
  }
  Int128 kind = number.find_first_of("dD") == s::string_view::npos ? 4 : 8;
  if (suffix != s::string_view::npos) {
    s::string_view name = text.substr(suffix + 1);
    if (s::isdigit(static_cast<unsigned char>(name.front()))) {
      kind = integer_constant(name).value_or(0);
    } else {
      if (mEvaluation != nullptr) define_known(name);
      auto it = mUnit.params.find(SymbolTable::key(name));
      if (it != mUnit.params.end() and it->second)
        kind = it->second->value.integer;
    }
  }
  return sign * real_constant(number, kind == 4 ? 4 : 8);
}

void Compiler::visit_variable(const Var& node) {
  // also the variable of an implied DO in an array constructor
  if (is_function_dummy(node.name))
    return push_loaded(place(cell(node.name, node.rtype)), mChunk.code.size(),
                       mDepth);
  if (mData.active != nullptr)
    if (auto value = loop_value(node.name))
      return push_constant(*value, node.rtype);
  if (mEvaluation != nullptr)
    if (auto value = mEvaluation->env.loop(node.name))
      return push_constant(Constant{.integer = *value}, node.rtype);
  auto sym = mUnit.symbols->find(node.name);
  if (sym and sym->get().is_param() and not sym->get().is_array()) {
    if (mEvaluation != nullptr) define_known(node.name);
    const ParamValue& param = param_value(node.name);
    return push_constant(param.value, param.type);
  }
  if (sym and sym->get().is_array())
    error("the array " + quoted(node.name) +
          " without subscripts where a scalar is needed");
  need_value();
  push_loaded(place(cell(node.name, node.rtype)), mChunk.code.size(), mDepth);
}

const Compiler::ParamValue& Compiler::param_value(
    s::string_view name) const
{
  auto it = SymbolTable::is_key(name)
      ? mUnit.params.find(name) : mUnit.params.find(SymbolTable::key(name));
  if (it == mUnit.params.end() or not it->second)
    unsupported("the value of the PARAMETER " + quoted(name));
  return *it->second;
}

void Compiler::visit_substring(const Substring& node) {
  auto* var = dynamic_cast<const Var*>(node.target);
  bool param = var != nullptr and mUnit.symbols->find(var->name) and
               mUnit.symbols->find(var->name)->get().is_param();
  if (var != nullptr and not param) need_value();
  // of a dummy only the characters of the substring must be there
  if (var != nullptr and not param and
      cell(var->name, var->rtype).ref != NO_REF) {
    push_operand(FunType(TY::CHARACTER, VT::VARLEN), mChunk.code.size(),
                 mDepth);
    push_task(EK::REF_TEXT, &node);
    push_task(EK::ARG_SUBSTR, &node);
    push_bounds(node);
    return push_task(EK::ARGUMENT, var);
  }
  push_task(EK::SUBSTR, &node);
  push_bounds(node);
  push_task(EK::VISIT, node.target);
}

// Converts the top operand to type to, of which only the length may differ
// when it is CHARACTER.
void Compiler::convert_top(FunType to) {
  Operand& top = mOperands.back();
  FunType from = top.type;
  if (from.type == to.type and
      (from.type == TY::CHARACTER ? not top.hollerith : from.size == to.size))
    return;
  if (not top.hollerith and not assignable(to.type, from.type))
    error("cannot convert " + type_text(from) + " to " + type_text(to));
  if (to.type == TY::CHARACTER) return;
  if (top.kind == OK::CONSTANT) {
    Operand old = pop_operand();
    if (to.type == TY::INTEGER and not is_integral(from) and
        not old.hollerith and mEvaluation != nullptr and
        not fits_truncated(old.value.re, to.size))
      bad_constant(range_error(to.size));
    replace_constant(old,
                     old.hollerith ? hollerith_value(old, to)
                                   : convert_constant(old.value, from, to),
                     to);
    return;
  }
  emit_conversion(from, to);
  top.type = to;
}

void Compiler::pad_hollerith(const Operand& operand) {
  s::string text = constant_text(operand.value);
  text.resize((text.size() / 4 + 1) * 4, ' ');
  Constant padded;
  padded.text = add_text(text);
  padded.length = static_cast<s::uint32_t>(text.size());
  drop(operand);
  emit_constant(padded, operand.type);
}

// A Hollerith constant's characters as the bytes of a value of type to,
// blank padded; for LOGICAL the lowest bit, as gfortran takes it.
Constant Compiler::hollerith_value(const Operand& operand, FunType to) {
  s::string bytes = constant_text(operand.value);
  bytes.resize(16, ' ');
  auto* p = reinterpret_cast<const unsigned char*>(bytes.data());
  Constant value;
  switch (to.type) {
  case TY::REAL:
    value.re = load_as<float>(p);

  break; case TY::DOUBLE:
    value.re = load_as<double>(p);

  break; case TY::COMPLEX:
    if (to.size == 8) {
      value.re = load_as<float>(p);
      value.im = load_as<float>(p + 4);
    } else {
      value.re = load_as<double>(p);
      value.im = load_as<double>(p + 8);
    }

  break; case TY::LOGICAL:
    value.integer = *p & 1;

  break; default:
    value.integer = load_int(p, to.size);
  }
  return value;
}

// int_power: an INTEGER exponent of a REAL or COMPLEX base
void Compiler::finish_arithmetic(const BinaryOp& node, bool int_power) {
  Operand right = pop_operand();
  Operand left = pop_operand();
  FunType type = type_of(&node);
  check_type(type);
  if (left.kind == OK::CONSTANT and right.kind == OK::CONSTANT)
    if (s::optional<Constant> value = fold_arithmetic(
            node.op, type, left.value, right.value, int_power)) {
      replace_constant(left, *value, type);
      return;
    }
  // Z**0 is the constant 1, which GCC folds operations with (gfortran). For
  // the other types the result is the same without this. The base goes with
  // its checks, but not one that calls a procedure.
  if (type.type == TY::COMPLEX and int_power and mCallEnd <= left.code and
      right.kind == OK::CONSTANT and right.value.integer == 0) {
    Constant one;
    one.re = 1;
    replace_constant(left, one, type);
    return;
  }
  // C/1 and C/(-1) are no division, which makes a NaN of Inf (gfortran)
  if (type.type == TY::COMPLEX and node.op == BOP::DIV and
      right.kind == OK::CONSTANT and s::fabs(right.value.re) == 1 and
      right.value.im == 0) {
    drop(right);
    if (right.value.re < 0) emit(type.size == 8 ? Op::NEG_C8 : Op::NEG_C16);
    push_operand(type, left.code, left.depth);
    return;
  }
  if (not int_power) {
    emit(arithmetic_op(node.op, type));
    if (type.type == TY::INTEGER and
        (type.size < 4 or (type.size == 4 and (node.op == BOP::DIV or
                                               node.op == BOP::POW))))
      emit(type.size == 1 ? Op::SEXT_1 : type.size == 2 ? Op::SEXT_2
                                                        : Op::SEXT_4);
  } else if (type.type == TY::COMPLEX) {
    bool expanded = right.kind == OK::CONSTANT and
                    right.value.integer >= -1 and right.value.integer <= 2;
    emit(type.size == 8 ? Op::POWI_C8 : Op::POWI_C16, {expanded ? 1U : 0U});
  } else {
    s::uint32_t wide = right.type.size == 8 ? 1 : 0;
    emit(type.type == TY::REAL ? Op::POWI_R4 : Op::POWI_R8, {wide});
  }
  push_operand(type, left.code, left.depth);
}

void Compiler::finish_comparison(BOP op, FunType result) {
  Operand right = pop_operand();
  Operand left = pop_operand();
  FunType type = left.type;
  check_type(type);
  bool constant = left.kind == OK::CONSTANT and right.kind == OK::CONSTANT;
  bool text = type.type == TY::CHARACTER;
  if (constant) {
    Constant a = left.value;
    Constant b = right.value;
    if (text) {
      a.integer = compare_text(constant_text(a), constant_text(b));
      b.integer = 0;
    }
    if (not is_numeric(type.type)) type = FunType(TY::INTEGER);
    if (op == BOP::EQV) op = BOP::EQ;
    if (op == BOP::NEQV) op = BOP::NE;
    Constant value;
    value.integer = fold_comparison(op, type, a, b) ? 1 : 0;
    replace_constant(left, value, result);
    return;
  }
  if (text) {
    emit(Op::COMPARE_S);
    emit_value(0, Op::CONST_I);
  }
  emit(comparison_op(op, type));
  push_operand(result, left.code, left.depth);
}

void Compiler::finish_unary(const UnaryOp& node) {
  Operand operand = pop_operand();
  FunType type = operand.type;
  check_type(type);
  if (operand.kind == OK::CONSTANT) {
    Constant value;
    if (node.op == UOP::NOT) value.integer = operand.value.integer == 0;
    else value = negated(operand.value, type);
    replace_constant(operand, value, type);
    return;
  }
  switch (type.type) {
  case TY::LOGICAL:
    emit(Op::NOT);

  break; case TY::INTEGER:
    emit(Op::NEG_I);
    if (type.size < 8)
      emit(type.size == 1 ? Op::SEXT_1 : type.size == 2 ? Op::SEXT_2
                                                        : Op::SEXT_4);

  break; case TY::REAL:
    emit(Op::NEG_R4);

  break; case TY::DOUBLE:
    emit(Op::NEG_R8);

  break; default:
    emit(type.size == 8 ? Op::NEG_C8 : Op::NEG_C16);
  }
  push_operand(type, operand.code, operand.depth);
}

void Compiler::finish_logical(const BinaryOp& node) {
  Operand right = pop_operand();
  Operand left = pop_operand();
  s::size_t jump = mDecisions.back();
  mDecisions.pop_back();
  if (left.kind == OK::CONSTANT and right.kind == OK::CONSTANT) {
    Constant value;
    value.integer = node.op == BOP::AND
        ? left.value.integer & right.value.integer
        : left.value.integer | right.value.integer;
    replace_constant(left, value, type_of(&node));
    return;
  }
  patch(jump);
  push_operand(type_of(&node), left.code, left.depth);
}

void Compiler::finish_concat(s::size_t count) {
  auto first = mOperands.end() - static_cast<s::ptrdiff_t>(count);
  s::size_t code = first->code;
  s::size_t depth = first->depth;
  if (s::all_of(first, mOperands.end(), [](const Operand& o) {
        return o.kind == OK::CONSTANT;
      })) {
    s::string text;
    for (auto it = first; it != mOperands.end(); ++it)
      text.append(mChunk.text, it->value.text, it->value.length);
    Constant value;
    value.text = add_text(text);
    value.length = static_cast<s::uint32_t>(text.size());
    truncate(code, depth);
    mOperands.erase(first, mOperands.end());
    push_constant(value, FunType(TY::CHARACTER, text.size()));
    return;
  }
  mOperands.erase(first, mOperands.end());
  if (2 * count > INT32_MAX) error("too many operands of //");
  emit(Op::CONCAT, {static_cast<s::uint32_t>(count)},
       static_cast<int>(2 * count));
  mTemps = true;
  push_operand(FunType(TY::CHARACTER, VT::VARLEN), code, depth);
}

// Constant bounds within a constant or a variable give a part of it at
// compile time; others are checked at run time.
void Compiler::finish_substring(const Substring& node) {
  Constant first;
  first.integer = 1;
  Constant last;
  s::uint32_t given = 0;
  bool constant = true;
  if (node.last != nullptr) {
    Operand bound = pop_operand();
    constant = bound.kind == OK::CONSTANT;
    last = bound.value;
    given |= SUBSTR_LAST;
  }
  if (node.first != nullptr) {
    Operand bound = pop_operand();
    constant = constant and bound.kind == OK::CONSTANT;
    first = bound.value;
    given |= SUBSTR_FIRST;
  }
  Operand target = pop_operand();
  s::uint32_t length = target.value.length;
  if (node.last == nullptr) last.integer = length;
  bool empty = first.integer > last.integer;
  if (constant and target.kind != OK::COMPUTED and
      (empty or (first.integer >= 1 and last.integer <= length))) {
    Constant part;
    part.text = target.value.text;
    if (not empty) {
      part.text += static_cast<s::uint32_t>(first.integer - 1);
      part.length = static_cast<s::uint32_t>(last.integer - first.integer + 1);
    }
    FunType type(TY::CHARACTER, part.length);
    if (target.kind == OK::CONSTANT) {
      replace_constant(target, part, type);
    } else {
      drop(target);
      push_loaded(Place{type, PK::FIXED, part.text, NO_REF}, target.code,
                  target.depth);
    }
    return;
  }
  emit(Op::SUBSTR, {given, substring_name(node)}, 2 + s::popcount(given));
  push_operand(FunType(TY::CHARACTER, VT::VARLEN), target.code, target.depth);
}

// The index of the name of what the substring is taken of.
s::uint32_t Compiler::substring_name(const Substring& node) {
  const ASTNode* root = node.target;
  if (auto* element = dynamic_cast<const Indexing*>(root))
    root = element->variable;
  auto* variable = dynamic_cast<const Var*>(root);
  return add_name(variable == nullptr ? s::string("a constant")
                                      : SymbolTable::key(variable->name));
}

// The array that node has a part of, in cell array.
s::uint32_t Compiler::subscripted_array(
    const Indexing& node,
    const Cell& array) const
{
  s::uint32_t index = array.array;
  if (index == SCALAR)
    unsupported(quoted(node.variable->name) + " with subscripts");
  s::size_t rank = mChunk.arrays[index].dims.size();
  if (node.indexes->indexes.size() != rank)
    error("the array " + quoted(node.variable->name) + " has " +
          s::to_string(rank) + " dimensions");
  return index;
}

// Where the element is whose subscripts are the top operands. Constant
// subscripts within the bounds need no code.
Compiler::Place Compiler::element_place(const Indexing& node) {
  Cell array = cell(node.variable->name, node.variable->rtype);
  const ArrayDesc& desc = mChunk.arrays[subscripted_array(node, array)];
  s::size_t rank = desc.dims.size();
  auto first = mOperands.end() - static_cast<s::ptrdiff_t>(rank);
  s::uint64_t offset = desc.base;
  bool constant = array.ref == NO_REF and desc.constant == nullptr;
  for (s::size_t i = 0; i < rank and constant; ++i) {
    const Operand& index = first[static_cast<s::ptrdiff_t>(i)];
    const ArrayDim& dim = desc.dims[i];
    constant = index.kind == OK::CONSTANT and
               index.value.integer >= dim.lower and
               index.value.integer <= dim.upper;
    if (constant)
      offset += static_cast<s::uint64_t>(index.value.integer - dim.lower) *
                dim.stride;
  }
  if (constant and desc.count == 0) constant = false;
  if (constant) drop(*first);
  mOperands.erase(first, mOperands.end());
  if (constant)
    return Place{array.type, PK::FIXED, static_cast<s::uint32_t>(offset),
                 NO_REF};
  emit(rank == 1 ? Op::ELEM1 : rank == 2 ? Op::ELEM2 : Op::ELEM,
       {array.array}, static_cast<int>(rank));
  return Place{array.type, PK::COMPUTED, 0, array.ref};
}

// Whether value is the one the parser found for the INTEGER PARAMETER node,
// but for the bits past its kind.
bool Compiler::same_value(const Constant& value, const Param& node) {
  return wrap_int(static_cast<s::int64_t>(value.integer), node.type.size) ==
         wrap_int(*node.int_value, node.type.size);
}

// Whether the parser and the compiler compute the same value for an INTEGER
// constant expression that is no error: one of INTEGER constants, operations
// and PARAMETERs that have one value. The parser computes REAL ones with the
// functions of the platform, which may differ in the last digit.
bool Compiler::is_exact(const ASTNode* node) {
  s::vector<const ASTNode*> todo{node};
  while (not todo.empty()) {
    const ASTNode* n = todo.back();
    todo.pop_back();
    if (n == nullptr) continue;
    if (type_of(n).type != TY::INTEGER) return false;
    if (auto* var = dynamic_cast<const Var*>(n)) {
      auto sym = mUnit.symbols->find(var->name);
      if (not sym or not sym->get().is_param()) return false;
      const Param& param = *sym->get().param;
      auto it = mUnit.params.find(SymbolTable::key(var->name));
      if (not param.int_value or it == mUnit.params.end() or
          not it->second or not same_value(it->second->value, param))
        return false;
    }
    // a KIND argument has its value from the compiler only
    auto* call = dynamic_cast<const Call*>(n);
    auto info = call != nullptr ? intrinsic(call->name) : s::nullopt;
    s::size_t kind = info ? info->get().kind_index : 0;
    s::vector<const ASTNode*> parts = operands(n);
    for (s::size_t i = 0; i < parts.size(); ++i)
      if (kind == 0 or i != kind) todo.push_back(parts[i]);
  }
  return true;
}

// Folds the value of a PARAMETER when it is defined, so a chain of them
// does not recurse. What is not supported is an error only when used: the
// parser may have folded the value (a reference to an intrinsic). A
// constant_error is one here. The parser has found that of an array.
void Compiler::define_param(const Param& node) {
  if (node.array != nullptr) return;
  // 0: not the first one of its statement
  if (node.line != 0) mLine = node.line;
  s::size_t tasks = mTasks.size();
  s::size_t code = mChunk.code.size();
  s::optional<ParamValue> param;
  FunType type = node.type;
  try {
    check_type(type);
    Operand value = compile_expr(node.value);
    if (value.kind == OK::CONSTANT) {
      mOperands.push_back(value);
      convert_top(type);
      value = pop_operand();
      if (type.type == TY::CHARACTER) {
        if (not type.varlen and type.size != value.value.length) {
          s::string text = constant_text(value.value);
          text.resize(type.size, ' ');
          value.value.text = add_text(text);
        }
        if (type.varlen) type = FunType(TY::CHARACTER, value.value.length);
        value.value.length = static_cast<s::uint32_t>(type.size);
      }
      // The parser found its value without the kinds for which the expression
      // is an error, and has used it already, in lengths and bounds.
      if (node.any_kind and not same_value(value.value, node) and
          is_exact(node.value))
        bad_constant("the value of the PARAMETER " + quoted(node.name) +
                     " exceeds the range of its kind");
      param = ParamValue{value.value, type};
    }
  } catch (const constant_error&) {
    throw;
  } catch (const compile_error&) {
    mTasks.resize(tasks, ExprTask{nullptr, type, 0, EK::VISIT, IF::CONVERT});
    mOperands.clear();
    mDecisions.clear();
    mElements.clear();
  }
  truncate(code, 0);
  if (not param and (node.int_value or node.real_value)) {
    param = ParamValue{{}, type};
    param->value.integer = node.int_value.value_or(0);
    param->value.re = node.real_value.value_or(0);
    param->value.im = node.imag_value.value_or(0);
  }
  mUnit.params.insert_or_assign(SymbolTable::key(node.name), param);
}

// ------------------------------------------------------------------
// statements
// ------------------------------------------------------------------

// Whether the name alone is that of a procedure, not of a function's result.
bool Compiler::is_procedure_name(const ASTNode* node) const {
  auto* var = dynamic_cast<const Var*>(node);
  if (var == nullptr or is_function_dummy(var->name)) return false;
  s::string name = SymbolTable::key(var->name);
  // a subroutine may name itself
  if (mUnit.source.parameters != nullptr and
      mUnit.source.function == nullptr and
      name == mChunk.units[mUnit.index].name)
    return true;
  auto sym = mUnit.symbols->find(name);
  return sym and sym->get().is_procedure() and
         not mUnit.results.contains(name);
}

// From here on, or from the start of the file or block, there is a POLL
// before each statement. Others do not pay for them.
void Compiler::use_polls() {
  if (mPolls) return;
  mPolls = true;
  throw needs_polls{};
}

// Whether a branch may go to the statement.
bool Compiler::is_executable(const ASTNode* node) {
  return dynamic_cast<const Assign*>(node) != nullptr or
         dynamic_cast<const Continue*>(node) != nullptr or
         dynamic_cast<const If*>(node) != nullptr or
         dynamic_cast<const Do*>(node) != nullptr or
         dynamic_cast<const DoWhile*>(node) != nullptr or
         dynamic_cast<const IoStmt*>(node) != nullptr or
         dynamic_cast<const Goto*>(node) != nullptr or
         dynamic_cast<const ComputedGoto*>(node) != nullptr or
         dynamic_cast<const ArithIf*>(node) != nullptr or
         dynamic_cast<const AssignLabel*>(node) != nullptr or
         dynamic_cast<const Stop*>(node) != nullptr or
         dynamic_cast<const Pause*>(node) != nullptr or
         dynamic_cast<const Return*>(node) != nullptr or
         dynamic_cast<const Call*>(node) != nullptr;
}

// The statements from index first on.
void Compiler::compile_body(const s::vector<ASTNode*>& body, s::size_t first) {
  push_stmt(SK::BLOCK, nullptr, &body, first);
  while (not mWork.empty()) {
    StmtTask task = mWork.back();
    mWork.pop_back();
    assert(mDepth == 0 and mOperands.empty());
    switch (task.kind) {
    case SK::BLOCK: {
      if (task.index == task.list->size()) break;
      const ASTNode* node = (*task.list)[task.index];
      ++task.index;
      mWork.push_back(task);
      if (node->line != 0) mLine = node->line;
      if (node->label != kInvalidLabel) define_label(node);
      if (mPolls and is_executable(node)) emit_poll();
      statement(node);
    }

    break; case SK::BRANCH:
      branch(static_cast<const If&>(*task.node), task.index);

    break; case SK::LOOP_END:
      loop_end(task.node);

    break; case SK::TERMINAL_COPY_END:
      close_terminal_copy(mUnit.terminals.at(mCopy.label));

    break; case SK::ITEMS:
      if (task.index == task.list->size()) break;
      push_stmt(SK::ITEMS, task.node, task.list, task.index + 1);
      io_item(static_cast<const IoStmt&>(*task.node),
              (*task.list)[task.index]);

    break; case SK::IMPLIED_END:
      emit_next(static_cast<const ImpliedDo*>(task.node)->variable);
      close_loop();
      if (task.index != 0) patch(task.index);

    break; case SK::IO_END:
      io_end(static_cast<const IoStmt&>(*task.node));

    break; default:
      assert(false); // should never get here
    }
  }
}

void Compiler::statement(const ASTNode* node) {
  mCheckTrips = MAX_CHECK_TRIPS;
  if (auto* n = dynamic_cast<const Assign*>(node)) return assign(*n);
  if (auto* n = dynamic_cast<const If*>(node)) {
    if (const Goto* jump = conditional_goto(*n)) {
      condition(n->conditions.front());
      free_temps();
      append_word(static_cast<s::uint32_t>(Op::JUMP_TRUE));
      --mDepth;
      return jump_to(jump->labels.front());
    }
    mBranches.emplace_back();
    return branch(*n, 0);
  }
  if (auto* n = dynamic_cast<const Do*>(node)) {
    open_do(n->variable, n->first, n->last, n->step, &n->body.stmts,
            n->terminal);
    push_stmt(SK::LOOP_END, n);
    return push_stmt(SK::BLOCK, nullptr, &n->body.stmts);
  }
  if (auto* n = dynamic_cast<const DoWhile*>(node)) return open_do_while(*n);
  if (auto* n = dynamic_cast<const Goto*>(node)) {
    if (n->var != nullptr) return assigned_goto(*n);
    append_word(static_cast<s::uint32_t>(Op::JUMP));
    return jump_to(n->labels.front());
  }
  if (auto* n = dynamic_cast<const ComputedGoto*>(node))
    return computed_goto(*n);
  if (auto* n = dynamic_cast<const ArithIf*>(node)) return arith_if(*n);
  if (auto* n = dynamic_cast<const AssignLabel*>(node))
    return assign_label(*n);
  if (auto* n = dynamic_cast<const Stop*>(node))
    return stop(n->message, false);
  if (auto* n = dynamic_cast<const Pause*>(node))
    return stop(n->message, true);
  if (dynamic_cast<const Print*>(node) != nullptr or
      dynamic_cast<const Write*>(node) != nullptr or
      dynamic_cast<const Read*>(node) != nullptr)
    return io_statement(static_cast<const IoStmt&>(*node));
  if (auto* n = dynamic_cast<const Open*>(node))
    return file_statement(*n, Op::OPEN);
  if (auto* n = dynamic_cast<const Close*>(node))
    return file_statement(*n, Op::CLOSE);
  if (auto* n = dynamic_cast<const Inquire*>(node)) return inquire(*n);
  if (auto* n = dynamic_cast<const Rewind*>(node))
    return file_statement(*n, Op::REWIND);
  if (auto* n = dynamic_cast<const Backspace*>(node))
    return file_statement(*n, Op::BACKSPACE);
  if (auto* n = dynamic_cast<const Endfile*>(node))
    return file_statement(*n, Op::ENDFILE);
  if (auto* n = dynamic_cast<const Format*>(node)) {
    mUnit.format_nodes.emplace(n->label, n);
    if (in_main()) mSession->undo.format_nodes.push_back(n->label);
    return;
  }
  if (auto* n = dynamic_cast<const Return*>(node))
    return return_statement(n->expr);
  if (auto* n = dynamic_cast<const Call*>(node)) return call_statement(*n);
  if (auto* n = dynamic_cast<const Param*>(node)) return define_param(*n);
  if (dynamic_cast<const Entry*>(node) != nullptr)
    mUnit.starts.push_back(here());
  // CONTINUE, and declarations: the symbol table has what they say
}

void Compiler::assign(const Assign& node) {
  // the kind of the target is asked once, as most are variables or elements
  auto* element = dynamic_cast<const Indexing*>(node.variable);
  if (element != nullptr ? has_triplet(*element) or has_vectors(element)
                         : names_array(node.variable))
    return assign_array(node.variable, node.expr);
  FunType type = node_type(node.variable);
  if (type.type == TY::CHARACTER) {
    compile_as(node.expr, type);
    compile_expr(node.variable);
    emit(Op::STORE_S);
    return free_temps();
  }
  check_type(type);
  compile_as(node.expr, type);
  store(node.variable, type);
  free_temps();
}

// Stores the value on the stack in a variable or array element of type type.
void Compiler::store(const ASTNode* variable, FunType type) {
  if (auto* element = dynamic_cast<const Indexing*>(variable)) {
    s::size_t base = mTasks.size();
    push_subscripts(*element);
    run_tasks(base);
    emit_store(element_place(*element));
  } else {
    emit_store(place(cell(static_cast<const Var*>(variable)->name, type)));
  }
}

// Compiles condition index of the IF, or its ELSE, after the block before.
void Compiler::branch(const If& node, s::size_t index) {
  if (index > 0) {
    close_block(mOpenBlocks.back());
    mOpenBlocks.pop_back();
    if (index < node.blocks.size())
      mBranches.back().ends.push_back(emit_jump(Op::JUMP));
    if (index <= node.conditions.size()) patch(mBranches.back().next);
  }
  if (index == node.blocks.size()) {
    for (s::size_t end : mBranches.back().ends)
      patch(end);
    mBranches.pop_back();
    return;
  }
  if (index < node.conditions.size()) {
    if (index > 0 and node.blocks[index].line != 0)
      mLine = node.blocks[index].line;
    condition(node.conditions[index]);
    free_temps();
    mBranches.back().next = emit_jump(Op::JUMP_FALSE);
  }
  mOpenBlocks.push_back(open_block());
  push_stmt(SK::BRANCH, &node, nullptr, index + 1);
  push_stmt(SK::BLOCK, nullptr, &node.blocks[index].stmts);
}

// ------------------------------------------------------------------
// loops
// ------------------------------------------------------------------

void Compiler::open_loop(
    const s::vector<ASTNode*>* body,
    s::size_t exit,
    s::uint32_t cells,
    int terminal)
{
  if (terminal != kInvalidLabel) {
    s::vector<s::size_t>& loops = mUnit.terminals[terminal].loops;
    if (not loops.empty() and
        mLoops[loops.back()].gotos != mUnit.assigned_gotos)
      mLoops[loops.back()].lands = true;
    loops.push_back(mLoops.size());
  }
  int block = open_block();
  mOpenBlocks.push_back(block);
  mLoops.push_back(Loop{body, exit, mUnit.assigned_gotos, {}, here(), cells,
                        NO_CELLS, terminal, block, false});
}

void Compiler::open_do(
    const ASTNode* variable,
    const ASTNode* first,
    const ASTNode* last,
    const ASTNode* step,
    const s::vector<ASTNode*>* body,
    int terminal)
{
  auto& var = static_cast<const Var&>(*variable);
  FunType type = var.rtype;
  const Cell& cell = this->cell(var.name, type);
  s::uint32_t offset = cell.offset;
  s::uint32_t shadow = NO_CELLS;
  if (cell.ref != NO_REF)
    offset = shadow = allocate("DO " + SymbolTable::key(var.name), type,
                               type.size);
  for (const ASTNode* limit : {first, last, step})
    require(limit, {TY::INTEGER, TY::REAL, TY::DOUBLE}, "a DO parameter");
  compile_as(first, type);
  compile_as(last, type);
  if (step != nullptr) {
    compile_as(step, type);
  } else {
    Constant one;
    one.integer = 1;
    one.re = 1;
    emit_constant(one, type);
  }
  free_temps();
  // in a terminal copy the loops that end at the original count as open:
  // theirs are the cells it returns to
  s::size_t depth = mLoops.size() + mCopy.depth;
  if (mUnit.loop_cells.size() <= depth)
    mUnit.loop_cells.resize(depth + 1, NO_CELLS);
  s::uint32_t& cells = mUnit.loop_cells[depth];
  if (cells == NO_CELLS)
    cells = allocate("DO", FunType(TY::INTEGER, 8), 16);
  s::size_t exit = 0;
  if (type.type == TY::INTEGER)
    exit = emit_jump(
        Op::DO_I, {offset, cells, static_cast<s::uint32_t>(type.size)});
  else
    exit = emit_jump(type.type == TY::REAL ? Op::DO_R4 : Op::DO_R8,
                     {offset, cells});
  open_loop(body, exit, cells, terminal);
  mLoops.back().shadow = shadow;
  if (shadow != NO_CELLS) emit_shadow(var);
}

void Compiler::loop_end(const ASTNode* node) {
  const Loop& loop = mLoops.back();
  int label = loop.terminal;
  s::uint32_t next = here();
  mLine = node->line;
  // the body may have no statement
  emit_poll();
  if (auto* n = dynamic_cast<const Do*>(node)) {
    emit_next(n->variable);
  } else {
    patch(loop.exit);
    condition(static_cast<const DoWhile*>(node)->condition);
    free_temps();
    s::size_t back = emit_jump(Op::JUMP_TRUE);
    mChunk.code[back] = loop.start;
  }
  if (loop.lands)
    mUnit.terminals.at(label).landings.push_back(
        Landing{s::move(mLoops.back().landings), next, loop.block});
  close_loop();
  if (label == kInvalidLabel) return;
  Terminal& terminal = mUnit.terminals.at(label);
  if (terminal.loops.empty() and not terminal.landings.empty())
    open_terminal_copy(label, terminal);
}

// A branch from the body of an outer loop to the terminal statement it
// shares with loops inside it executes the statement and ends the outer
// loop's iteration (ADR-034). After the outermost of the loops follows one
// copy of the statement for all such branches: they note their loop in a
// cell, by which the copy returns to it.
void Compiler::open_terminal_copy(int label, Terminal& terminal) {
  if (mUnit.return_cell == NO_CELLS)
    mUnit.return_cell = allocate("RETURN", FunType(TY::INTEGER, 4), 4);
  mCopy = TerminalCopy{label, 0, emit_jump(Op::JUMP), terminal.depth,
                       terminal.block};
  s::vector<s::size_t> jumps;
  Constant index;
  for (const Landing& landing : terminal.landings) {
    for (s::size_t word : landing.words)
      patch(word);
    mUnit.landing_labels.push_back(LandingLabel{label, here(), landing.block});
    ++index.integer;
    emit_constant(index, FunType(TY::INTEGER));
    emit(Op::STORE_4, {mUnit.return_cell});
    jumps.push_back(emit_jump(Op::JUMP));
  }
  mCopy.start = here();
  for (s::size_t word : jumps)
    patch(word);
  mLine = terminal.node->line;
  push_stmt(SK::TERMINAL_COPY_END, nullptr);
  statement(terminal.node);
}

void Compiler::close_terminal_copy(Terminal& terminal) {
  emit(Op::LOAD_I4, {mUnit.return_cell});
  emit(Op::JUMP_TABLE,
       {static_cast<s::uint32_t>(terminal.landings.size())});
  for (const Landing& landing : terminal.landings)
    append_word(landing.next);
  patch(mCopy.skip);
  terminal.landings.clear();
  mCopy = TerminalCopy{};
}

// Steps a DO variable and goes on with the body or leaves the loop.
void Compiler::emit_next(const ASTNode* variable) {
  auto& var = static_cast<const Var&>(*variable);
  const Loop& loop = mLoops.back();
  s::uint32_t offset = loop.shadow != NO_CELLS
      ? loop.shadow : cell(var.name, var.rtype).offset;
  s::uint32_t cells = loop.cells;
  auto size = static_cast<s::uint32_t>(var.rtype.size);
  if (loop.shadow != NO_CELLS) {
    // a procedure may have changed the dummy
    emit_load(place(cell(var.name, var.rtype)));
    emit_store(Place{var.rtype, PK::FIXED, loop.shadow, NO_REF});
  }
  if (var.rtype.type == TY::REAL)
    emit(Op::NEXT_R4, {offset, cells, loop.start});
  else if (var.rtype.type == TY::DOUBLE)
    emit(Op::NEXT_R8, {offset, cells, loop.start});
  else if (size == 4)
    emit(Op::NEXT_I4, {offset, cells, loop.start});
  else
    emit(Op::NEXT_I, {offset, cells, size, loop.start});
  patch(loop.exit);
  if (loop.shadow != NO_CELLS) emit_shadow(var);
}

// Sets a DO variable that is a dummy to the one the loop steps.
void Compiler::emit_shadow(const Var& variable) {
  emit_load(Place{variable.rtype, PK::FIXED, mLoops.back().shadow, NO_REF});
  emit_store(place(cell(variable.name, variable.rtype)));
}

void Compiler::close_loop() {
  const Loop& loop = mLoops.back();
  close_block(loop.block);
  mOpenBlocks.pop_back();
  if (loop.terminal != kInvalidLabel)
    mUnit.terminals.at(loop.terminal).loops.pop_back();
  mLoops.pop_back();
}

// ------------------------------------------------------------------
// labels and branches
// ------------------------------------------------------------------

// Only executable statements are branch targets, not FORMATs.
void Compiler::define_label(const ASTNode* node) {
  if (not is_executable(node)) return;
  mUnit.labels[node->label] = LabelDef{here(), mOpenBlocks.back()};
  if (in_main()) mSession->undo.labels.push_back(node->label);
  auto it = mUnit.terminals.find(node->label);
  if (it == mUnit.terminals.end() or it->second.loops.empty()) return;
  it->second.node = node;
  it->second.depth = mLoops.size();
  it->second.block = mOpenBlocks.back();
}

// Appends the target of a branch to label. A branch to the terminal of open
// loops means the one of the innermost of them; when that one is not in this
// loop's body itself but in a loop inside it that shares it, the branch goes
// to a copy (open_terminal_copy).
void Compiler::jump_to(int label) {
  append_word(0);
  s::size_t word = mChunk.code.size() - 1;
  if (label == mCopy.label) {
    mChunk.code[word] = mCopy.start;
    return;
  }
  auto open = mUnit.terminals.find(label);
  if (open != mUnit.terminals.end() and not open->second.loops.empty()) {
    Loop& loop = mLoops[open->second.loops.back()];
    if (loop.body->back()->label != label) {
      loop.landings.push_back(word);
      loop.lands = true;
      return;
    }
  }
  mUnit.label_refs.push_back(LabelRef{word, label});
}

void Compiler::computed_goto(const ComputedGoto& node) {
  require(node.index, {TY::INTEGER}, "computed GO TO index");
  compile_as(node.index, FunType(TY::INTEGER, 8));
  free_temps();
  emit(Op::JUMP_TABLE, {static_cast<s::uint32_t>(node.labels.size())});
  for (int label : node.labels)
    jump_to(label);
}

void Compiler::arith_if(const ArithIf& node) {
  require(node.expr, {TY::INTEGER, TY::REAL, TY::DOUBLE},
          "arithmetic IF expression");
  FunType type = compile_expr(node.expr).type;
  check_type(type);
  free_temps();
  Op op = type.type == TY::INTEGER ? Op::SIGN_JUMP_I
        : type.type == TY::REAL ? Op::SIGN_JUMP_R4 : Op::SIGN_JUMP_R8;
  append_word(static_cast<s::uint32_t>(op));
  mDepth -= static_cast<s::size_t>(op_info(op).pops);
  for (int label : node.labels)
    jump_to(label);
}

// The variable holds the label itself. In a terminal copy the GO TO stands
// where the original does, but for the statement's own label.
void Compiler::assigned_goto(const Goto& node) {
  s::vector<int> labels = node.labels;
  s::sort(labels.begin(), labels.end());
  bool copy = mCopy.label != kInvalidLabel;
  if (copy and (labels.empty() or
                s::binary_search(labels.begin(), labels.end(),
                                 mCopy.label))) {
    Constant label;
    label.integer = mCopy.label;
    compile_expr(node.var);
    emit_constant(label, FunType(TY::INTEGER));
    emit(Op::EQ_I);
    s::size_t word = emit_jump(Op::JUMP_TRUE);
    mChunk.code[word] = mCopy.start;
  }
  s::uint32_t list = Chunk::NO_LIST;
  if (not labels.empty()) {
    list = static_cast<s::uint32_t>(mChunk.label_lists.size());
    mChunk.label_lists.push_back(s::move(labels));
  }
  compile_expr(node.var);
  int block = copy ? mCopy.block : mOpenBlocks.back();
  emit(Op::JUMP_LABEL,
       {list, static_cast<s::uint32_t>(mBlocks[block].enter)});
  ++mUnit.assigned_gotos;
}

void Compiler::assign_label(const AssignLabel& node) {
  auto& var = static_cast<const Var&>(*node.variable);
  Constant label;
  label.integer = node.target;
  emit_constant(label, var.rtype);
  emit_store(place(cell(var.name, var.rtype)));
  mUnit.assigned_labels.push_back(node.target);
}

void Compiler::resolve_labels() {
  for (const LabelRef& ref : mUnit.label_refs) {
    auto it = mUnit.labels.find(ref.label);
    if (it == mUnit.labels.end())
      error("label " + s::to_string(ref.label) + " is not defined");
    mChunk.code[ref.word] = it->second.target;
  }
  s::sort(mUnit.assigned_labels.begin(), mUnit.assigned_labels.end());
  auto end = s::unique(mUnit.assigned_labels.begin(),
                       mUnit.assigned_labels.end());
  mUnit.assigned_labels.erase(end, mUnit.assigned_labels.end());
  if (mUnit.assigned_gotos == 0) return;
  for (int label : mUnit.assigned_labels)
    if (auto it = mUnit.labels.find(label); it != mUnit.labels.end())
      add_label(label, it->second.target, it->second.block);
  for (const LandingLabel& l : mUnit.landing_labels)
    if (s::binary_search(mUnit.assigned_labels.begin(),
                         mUnit.assigned_labels.end(), l.label))
      add_label(l.label, l.target, l.block);
}

// ------------------------------------------------------------------
// STOP and PAUSE
// ------------------------------------------------------------------

void Compiler::stop(const ASTNode* message, bool pause) {
  if (message == nullptr) return emit(pause ? Op::PAUSE : Op::STOP);
  require(message, {TY::INTEGER, TY::CHARACTER},
          pause ? "PAUSE code" : "STOP code");
  if (type_of(message).type == TY::CHARACTER) {
    compile_expr(message);
    emit(pause ? Op::PAUSE_S : Op::STOP_S);
  } else {
    compile_as(message, FunType(TY::INTEGER, 8));
    emit(pause ? Op::PAUSE_I : Op::STOP_I);
  }
  free_temps();
}

} // namespace f77i
