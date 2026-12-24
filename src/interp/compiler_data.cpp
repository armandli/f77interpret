#include <compiler.h>

#include <cassert>
#include <cmath>
#include <cstring>

#include <algorithm>
#include <utility>

#include <arith.h>
#include <typing.h>

// COMMON blocks and the values that DATA gives before the program starts
// (ADR-049).

namespace f77i {

namespace {

// Equal values of up to so many bytes stay within a run of different ones.
constexpr s::size_t DENSE_BYTES = 64;

// Limits for all DATA of a program: steps of implied DOs, records of initial
// values and their bytes. They stop input that would take minutes or
// gigabytes. A trip takes a step for each of its items and one for its end:
// (A(I), I = 1, N) are 2 * N.
constexpr s::uint64_t MAX_DATA_STEPS = 200'000'000;
constexpr s::uint64_t MAX_DATA_RECORDS = 4'000'000;
constexpr s::uint64_t MAX_DATA_BYTES = 268'435'456;

template <typename T>
void append_as(s::string& out, T value) {
  char bytes[sizeof(T)];
  s::memcpy(bytes, &value, sizeof(T));
  out.append(bytes, sizeof(T));
}

s::string repeated_text(s::string_view text, s::size_t count) {
  s::string out;
  out.reserve(text.size() * count);
  for (s::size_t i = 0; i < count; ++i)
    out += text;
  return out;
}

// The variable of an EQUIVALENCE item or a DATA item that is no implied DO.
const Var& item_variable(const ASTNode* node) {
  if (auto* part = dynamic_cast<const Substring*>(node)) node = part->target;
  if (auto* element = dynamic_cast<const Indexing*>(node))
    return *element->variable;
  return static_cast<const Var&>(*node);
}

} // namespace

// ------------------------------------------------------------------
// COMMON
// ------------------------------------------------------------------

// Finds the size of each block, the largest any unit gives it: a unit that
// is compiled first places a block for all. What a unit does wrong is
// reported when it turns out to be needed.
void Compiler::measure_areas() {
  for (const Source& source : mFile) {
    if (not source.commons) continue;
    open_unit(source);
    try {
      lay_out_commons();
    } catch (const compile_error&) {
      mTasks.clear();
      mOperands.clear();
      mDecisions.clear();
    }
    mChunk = Chunk{};
    mConstants.clear();
    mNames.clear();
    mDepth = 0;
  }
}

// Gives the names in the unit's COMMON blocks their places.
void Compiler::lay_out_commons() {
  int line = mLine;
  mUnit.laid_out = true;
  // the bounds of its arrays may use them
  if (not mUnit.runs)
    for (const ASTNode* node : mUnit.source.body->stmts)
      if (auto* param = dynamic_cast<const Param*>(node)) define_param(*param);
  for (const ASTNode* node : mUnit.source.body->stmts)
    if (auto* common = dynamic_cast<const Common*>(node))
      lay_out_common(*common);
  mLine = line;
}

// A later COMMON statement for the same block goes on with it. Variables are
// aligned as gfortran does it, a COMPLEX one like its parts.
void Compiler::lay_out_common(const Common& node) {
  mLine = node.line;
  s::string name = "/" + SymbolTable::key(node.name) + "/";
  auto [it, inserted] = mAreaNames.try_emplace(
      name, static_cast<s::uint32_t>(mAreas.size()));
  if (inserted) mAreas.push_back(Area{name, 0, NO_CELLS, {}, {}});
  Area& area = mAreas[it->second];
  s::uint64_t& size = mUnit.area_sizes[it->second];
  for (s::string_view variable : node.variables) {
    s::string key = SymbolTable::key(variable);
    FunType type = mUnit.symbols->type_of(key);
    check_type(type);
    auto sym = mUnit.symbols->find(key);
    s::uint64_t bytes = sym->get().is_array()
        ? array_shape(key, type, *sym->get().dims).extent : type.size;
    s::uint64_t align = alignment(type);
    s::uint64_t offset = (size + align - 1) / align * align;
    if (offset + bytes > MAX_STORAGE)
      error("the storage of the COMMON block " + quoted(name) +
            " exceeds the limit of " + s::to_string(MAX_STORAGE) +
            " bytes for a program");
    size = offset + bytes;
    mUnit.members.emplace(
        s::move(key),
        Member{it->second, static_cast<s::uint32_t>(offset)});
    if (not mUnit.runs or bytes == 0) continue;
    EG kind = type.type == TY::CHARACTER ? EG::TEXT : EG::OTHER;
    area.edges.push_back(Edge{static_cast<s::uint32_t>(offset), 1, kind});
    area.edges.push_back(Edge{static_cast<s::uint32_t>(size), -1, kind});
  }
  area.size = s::max(area.size, size);
}

// name is a key
s::optional<Compiler::Member> Compiler::common_member(s::string_view name) {
  auto sym = mUnit.symbols->find(name);
  if (not sym or not sym->get().in_common) return s::nullopt;
  if (not mUnit.laid_out) lay_out_commons();
  auto it = mUnit.members.find(name);
  if (it == mUnit.members.end())
    unsupported("the COMMON variable " + quoted(name));
  return it->second;
}

// Where the block is, which its first use places.
s::uint32_t Compiler::area_offset(s::uint32_t index) {
  Area& area = mAreas[index];
  if (area.offset == NO_CELLS) {
    s::string prefix = s::exchange(mUnitPrefix, {});
    area.offset = allocate(area.name, FunType(TY::UNKNOWN), area.size);
    mUnitPrefix = s::move(prefix);
  }
  return area.offset;
}

// ------------------------------------------------------------------
// which DATA is needed
// ------------------------------------------------------------------

// All in body, also within DO and IF blocks: they are no executable
// statements (ADR-025).
s::vector<const Data*> Compiler::data_lists(const CmpStmt& body) {
  s::vector<const Data*> out;
  s::vector<s::pair<const s::vector<ASTNode*>*, s::size_t>> open{
      {&body.stmts, 0}};
  while (not open.empty()) {
    auto& [stmts, index] = open.back();
    if (index == stmts->size()) {
      open.pop_back();
      continue;
    }
    const ASTNode* node = (*stmts)[index++];
    if (auto* data = dynamic_cast<const Data*>(node)) {
      out.push_back(data);
    } else if (auto* loop = dynamic_cast<const Do*>(node)) {
      open.emplace_back(&loop->body.stmts, 0);
    } else if (auto* loop = dynamic_cast<const DoWhile*>(node)) {
      open.emplace_back(&loop->body.stmts, 0);
    } else if (auto* branches = dynamic_cast<const If*>(node)) {
      for (s::size_t i = branches->blocks.size(); i-- > 0;)
        open.emplace_back(&branches->blocks[i].stmts, 0);
    }
  }
  return out;
}

// The DATA of the unit just compiled. Of two values for an element the first
// in the source counts, but the last within one list (gfortran).
void Compiler::initialize_unit() {
  s::vector<const Data*> lists = data_lists(*mUnit.source.body);
  for (s::size_t i = lists.size(); i-- > 0;)
    initialize(*lists[i]);
  keep_runs();
}

// BLOCK DATA, and the DATA of units nothing calls, also give values to the
// blocks the program uses (gfortran).
void Compiler::initialize_others() {
  for (const Source& source : mFile) {
    if (not source.commons) continue;
    if (source.parameters == nullptr) {
      if (dynamic_cast<const BlockData*>(source.node) == nullptr) continue;
    } else if (mProcedures.find(SymbolTable::key(source.name))
                   ->second.second) {
      continue;
    }
    s::vector<const Data*> lists = data_lists(*source.body);
    if (lists.empty()) continue;
    open_unit(source);
    if (not initializes_common(lists)) continue;
    lay_out_commons();
    initialize_unit();
  }
}

// Whether the unit, which does not run, gives values to a block in use.
bool Compiler::initializes_common(const s::vector<const Data*>& lists) {
  bool used = false;
  bool linked = false;      // an EQUIVALENCE names a COMMON variable
  for (const ASTNode* node : mUnit.source.body->stmts) {
    if (auto* common = dynamic_cast<const Common*>(node)) {
      auto it = mAreaNames.find("/" + SymbolTable::key(common->name) + "/");
      used = used or (it != mAreaNames.end() and
                      mAreas[it->second].offset != NO_CELLS);
    } else if (auto* group = dynamic_cast<const Equivalence*>(node)) {
      for (const ASTNode* item : group->items) {
        s::string_view name = item_variable(item).name;
        linked = linked or mUnit.symbols->find(name)->get().in_common;
      }
    }
  }
  if (not used) return false;
  bool found = false;
  for (const Data* data : lists) {
    mLine = data->line;
    s::vector<const ASTNode*> nodes(data->variables.begin(),
                                    data->variables.end());
    while (not nodes.empty()) {
      const ASTNode* node = nodes.back();
      nodes.pop_back();
      if (auto* loop = dynamic_cast<const ImpliedDo*>(node)) {
        nodes.insert(nodes.end(), loop->items.begin(), loop->items.end());
        continue;
      }
      s::string_view name = item_variable(node).name;
      auto sym = mUnit.symbols->find(name);
      if (sym->get().in_common) found = true;
      else if (linked and sym->get().equivalenced)
        unsupported("initializing COMMON through the EQUIVALENCE of " +
                    quoted(name));
    }
  }
  return found;
}

// ------------------------------------------------------------------
// one DATA list
// ------------------------------------------------------------------

void Compiler::initialize(const Data& node) {
  mLine = node.line;
  open_list(node);
  for (s::size_t i = 0; i < mData.items.size(); ++i) {
    const DataItem& item = mData.items[i];
    switch (item.kind) {
    case DK::LOOP:
      if (not enter_loop(item, i)) i = item.link;

    break; case DK::NEXT: {
      DataLoop& loop = mData.loops.back();
      if (loop.left == 0) {
        mData.loops.pop_back();
        break;
      }
      --loop.left;
      loop.value += loop.step;
      i = item.link;
    }

    break; case DK::ARRAY:
      assign(item, item.cell.offset, item.cell.type, item.count);

    break; case DK::ELEMENT:
      assign_element(item);

    break; default:
      assert(false); // should never get here
    }
  }
  if (mData.left != 0 or next_value())
    error("DATA statement has more values than variables");
  mChunk.text.resize(mData.text);
}

// Lists the steps of the variable list: an implied DO is a LOOP, its items
// and a NEXT.
void Compiler::open_list(const Data& node) {
  mData = DataList{};
  mData.values = &node.values;
  mData.text = mChunk.text.size();
  // nullptr: the innermost implied DO ends
  s::vector<const ASTNode*> nodes(node.variables.rbegin(),
                                  node.variables.rend());
  while (not nodes.empty()) {
    const ASTNode* next = nodes.back();
    nodes.pop_back();
    auto* loop = dynamic_cast<const ImpliedDo*>(next);
    if (next != nullptr and loop == nullptr) {
      add_item(next);
      continue;
    }
    auto at = static_cast<s::uint32_t>(mData.items.size());
    DataItem item{next, Cell{FunType(TY::UNKNOWN), 0, 0, SCALAR, NO_REF},
                  nullptr, 0, static_cast<s::uint32_t>(mData.ends.size()), 0,
                  DK::LOOP};
    if (loop != nullptr) {
      add_index(loop->first, 1);
      add_index(loop->last, 1);
      add_index(loop->step, 1);
      mData.open.emplace_back(static_cast<const Var*>(loop->variable)->name,
                              at);
      nodes.push_back(nullptr);
      nodes.insert(nodes.end(), loop->items.rbegin(), loop->items.rend());
    } else {
      item.kind = DK::NEXT;
      item.link = mData.open.back().second;
      mData.items[item.link].link = at;
      mData.open.pop_back();
    }
    mData.items.push_back(item);
  }
}

void Compiler::add_item(const ASTNode* node) {
  auto* part = dynamic_cast<const Substring*>(node);
  auto* element = dynamic_cast<const Indexing*>(
      part != nullptr ? part->target : node);
  s::string key = SymbolTable::key(item_variable(node).name);
  FunType type = mUnit.symbols->type_of(key);
  auto sym = mUnit.symbols->find(key);
  bool array = sym->get().is_array() and element == nullptr;
  DataItem item{node, Cell{type, 0, 0, SCALAR, NO_REF}, nullptr, 1,
                static_cast<s::uint32_t>(mData.ends.size()), 0,
                array ? DK::ARRAY : DK::ELEMENT};
  // DATA of what the program does not use is not looked at further
  bool needed = mUnit.cells.contains(key);
  s::optional<Member> member = common_member(key);
  if (member)
    needed = mUnit.runs or mAreas[member->area].offset != NO_CELLS;
  if (needed) {
    item.cell = cell(key, type);
    item.written = &mWritten[item.cell.offset];
    if (member) item.written->area = member->area;
    if (array) item.count = mChunk.arrays[item.cell.array].count;
    if (element != nullptr)
      for (const ASTNode* index : element->indexes->indexes)
        add_index(index, 0);
    if (part != nullptr) {
      add_index(part->first, 1);
      add_index(part->last, static_cast<s::int64_t>(type.size));
    }
  } else if (array) {
    item.count = array_shape(key, type, *sym->get().dims).count;
  }
  mData.items.push_back(item);
}

// Adds an INTEGER expression, or the constant missing for an omitted one.
void Compiler::add_index(const ASTNode* node, s::int64_t missing) {
  auto start = static_cast<s::ptrdiff_t>(mData.ops.size());
  if (node == nullptr)
    mData.ops.push_back(IndexOp{missing, IK::CONSTANT});
  // from the root to the last operand: postfix order backwards
  s::vector<const ASTNode*> nodes{node};
  while (node != nullptr and not nodes.empty()) {
    const ASTNode* next = nodes.back();
    nodes.pop_back();
    if (auto* op = dynamic_cast<const UnaryOp*>(next)) {
      if (op->op == UOP::NEG) mData.ops.push_back(IndexOp{0, IK::NEGATE});
      nodes.push_back(op->expr);
    } else if (auto* op = dynamic_cast<const BinaryOp*>(next)) {
      static constexpr s::pair<BOP, IK> KINDS[] = {
        {BOP::ADD, IK::ADD}, {BOP::SUB, IK::SUB}, {BOP::MUL, IK::MUL},
        {BOP::DIV, IK::DIV}, {BOP::POW, IK::POW},
      };
      for (auto [from, kind] : KINDS)
        if (op->op == from) mData.ops.push_back(IndexOp{0, kind});
      nodes.push_back(op->left);
      nodes.push_back(op->right);
    } else {
      mData.ops.push_back(index_leaf(next));
    }
  }
  s::reverse(mData.ops.begin() + start, mData.ops.end());
  mData.ends.push_back(mData.ops.size());
}

Compiler::IndexOp Compiler::index_leaf(const ASTNode* node) {
  s::optional<Int128> value;
  if (auto* lit = dynamic_cast<const Lit*>(node)) {
    value = integer_constant(lit->value);
  } else if (auto* var = dynamic_cast<const Var*>(node)) {
    for (s::size_t i = mData.open.size(); i-- > 0;)
      if (same_name(mData.open[i].first, var->name))
        return IndexOp{static_cast<s::int64_t>(i), IK::LOOP};
    value = param_value(var->name).value.integer;
  } else if (auto* call = dynamic_cast<const Call*>(node)) {
    Operand operand = compile_expr(call);
    drop(operand);
    if (operand.kind != OK::CONSTANT or operand.type.type != TY::INTEGER)
      unsupported("a reference to the function " + quoted(call->name) +
                  " in a DATA list");
    value = operand.value.integer;
  } else {
    unsupported("this kind of expression in a DATA list");
  }
  if (not value or *value != static_cast<s::int64_t>(*value))
    error("a constant in a DATA list is too large");
  return IndexOp{static_cast<s::int64_t>(*value), IK::CONSTANT};
}

s::int64_t Compiler::index_value(s::size_t index) {
  s::vector<s::int64_t>& stack = mData.stack;
  stack.clear();
  s::size_t i = index == 0 ? 0 : mData.ends[index - 1];
  for (; i < mData.ends[index]; ++i) {
    const IndexOp& op = mData.ops[i];
    if (op.kind == IK::CONSTANT or op.kind == IK::LOOP) {
      stack.push_back(op.kind == IK::CONSTANT
                          ? op.value
                          : mData.loops[static_cast<s::size_t>(op.value)]
                                .value);
      continue;
    }
    Int128 right = stack.back();
    stack.pop_back();
    if (op.kind == IK::NEGATE) stack.push_back(0);
    Int128 value = stack.back();
    switch (op.kind) {
    case IK::ADD:
      value += right;

    break; case IK::SUB: case IK::NEGATE:
      value -= right;

    break; case IK::MUL:
      value *= right;

    break; default: {
      Constant a;
      Constant b;
      a.integer = value;
      b.integer = right;
      s::optional<Constant> result = fold_arithmetic(
          op.kind == IK::DIV ? BOP::DIV : BOP::POW, FunType(TY::INTEGER, 8),
          a, b, false);
      if (not result) error("division by zero in a DATA list");
      value = result->integer;
    }
    }
    if (value != static_cast<s::int64_t>(value))
      error("a value in a DATA list is out of range");
    stack.back() = static_cast<s::int64_t>(value);
  }
  return stack.back();
}

// Whether the implied DO, item number at, has a trip.
bool Compiler::enter_loop(const DataItem& item, s::size_t at) {
  s::int64_t first = index_value(item.index);
  s::int64_t last = index_value(item.index + 1);
  s::int64_t step = index_value(item.index + 2);
  if (step == 0) error("implied DO step must not be zero");
  Int128 trips = (Int128{last} - first + step) / step;
  if (trips <= 0) return false;
  if (trips > MAX_DATA_STEPS or
      trips * (item.link - at) > MAX_DATA_STEPS - mDataSteps)
    error("the implied DOs in DATA take more than " +
          s::to_string(MAX_DATA_STEPS) + " steps");
  mDataSteps += static_cast<s::uint64_t>(trips) * (item.link - at);
  mData.loops.push_back(
      DataLoop{first, step, static_cast<s::uint64_t>(trips - 1)});
  return true;
}

void Compiler::assign_element(const DataItem& item) {
  FunType type = item.cell.type;
  if (item.written == nullptr) return assign(item, 0, type, 1);
  s::uint64_t offset = item.cell.offset;
  s::size_t index = item.index;
  if (item.cell.array != SCALAR) {
    const ArrayDesc& array = mChunk.arrays[item.cell.array];
    for (const ArrayDim& dim : array.dims) {
      s::int64_t subscript = index_value(index++);
      Slot steps = static_cast<Slot>(subscript) -
                   static_cast<Slot>(dim.lower);
      if (steps >= dim.extent)
        error("the subscript " + s::to_string(subscript) + " of " +
              quoted(array.name) + " in a DATA list is outside " +
              s::to_string(dim.lower) + ":" + s::to_string(dim.upper));
      offset += steps * dim.stride;
    }
  }
  if (dynamic_cast<const Substring*>(item.node) != nullptr) {
    s::int64_t first = index_value(index);
    s::int64_t last = index_value(index + 1);
    if (first > last) {
      blank_element(item, offset, type.size);
      type.size = 0;
    } else {
      if (first < 1 or last > static_cast<s::int64_t>(type.size))
        error("the substring (" + s::to_string(first) + ":" +
              s::to_string(last) + ") of " +
              quoted(item_variable(item.node).name) +
              " in a DATA list is outside its " + s::to_string(type.size) +
              " characters");
      auto size = static_cast<s::size_t>(last - first + 1);
      if (size < type.size) blank_element(item, offset, type.size);
      offset += static_cast<s::uint64_t>(first - 1);
      type.size = size;
    }
  }
  assign(item, offset, type, 1);
}

// ------------------------------------------------------------------
// the values
// ------------------------------------------------------------------

// Takes values for count elements that follow each other from offset on.
void Compiler::assign(
    const DataItem& item,
    s::uint64_t offset,
    FunType type,
    s::uint64_t count)
{
  while (count != 0) {
    if (mData.left == 0 and not next_value())
      error("DATA statement has more variables than values");
    s::uint64_t taken = s::min(count, mData.left);
    if (item.written != nullptr) {
      convert_value(type);
      add_values(*item.written, offset, taken);
    }
    offset += taken * type.size;
    count -= taken;
    mData.left -= taken;
  }
}

bool Compiler::next_value() {
  while (mData.next < mData.values->size()) {
    mData.value = (*mData.values)[mData.next++];
    mData.left = 1;
    if (auto* repeat = dynamic_cast<const Repeat*>(mData.value)) {
      mData.value = repeat->value;
      mData.left = static_cast<s::uint64_t>(index_leaf(repeat->count).value);
    }
    mData.type = FunType(TY::UNKNOWN);
    if (mData.left != 0) return true;
  }
  return false;
}

// The value of a constant of the list, whose characters are added to
// Chunk::text.
Compiler::Operand Compiler::data_value(const ASTNode* node) {
  if (auto* sign = dynamic_cast<const UnaryOp*>(node)) {
    Operand value = data_value(sign->expr);
    if (sign->op == UOP::NEG) value.value = negated(value.value, value.type);
    return value;
  }
  if (auto* lit = dynamic_cast<const Lit*>(node)) return literal(*lit);
  if (auto* var = dynamic_cast<const Var*>(node)) {
    const ParamValue& param = param_value(var->name);
    return Operand{param.value, param.type, 0, 0, OK::CONSTANT, false};
  }
  // a substring of a constant
  Operand value = compile_expr(node);
  if (value.kind != OK::CONSTANT)
    unsupported("this kind of value in a DATA statement");
  drop(value);
  return value;
}

// Sets mData.bytes to the value in use as one of type type.
void Compiler::convert_value(FunType type) {
  if (mData.type.type == type.type and mData.type.size == type.size) return;
  mData.type = type;
  s::string& bytes = mData.bytes;
  bytes.clear();
  mChunk.text.resize(mData.text);
  auto incompatible = [&](s::string_view value) {
    error("incompatible types in DATA statement: " + s::string(value) +
          " value for " + type_keyword(type.type) + " variable");
  };
  Constant value;
  if (is_boz(mData.value)) {
    if (type.type != TY::INTEGER) incompatible("BOZ");
    value.integer = sign_extended(
        boz_bits(static_cast<const Lit*>(mData.value)->value), type.size);
  } else {
    Operand operand = data_value(mData.value);
    bool text = operand.type.type == TY::CHARACTER;
    if (text and (type.type == TY::CHARACTER or
                  (operand.hollerith and type.type != TY::LOGICAL))) {
      bytes = constant_text(operand.value);
      bytes.resize(type.size, ' ');
      return;
    }
    if (operand.hollerith) {
      value = hollerith_value(operand, type);
    } else {
      if (text or type.type == TY::CHARACTER or
          (type.type == TY::LOGICAL) != (operand.type.type == TY::LOGICAL))
        incompatible(type_keyword(operand.type.type));
      value = in_range(operand, type);
    }
  }
  switch (type.type) {
  case TY::REAL:
    append_as(bytes, static_cast<float>(value.re));

  break; case TY::DOUBLE:
    append_as(bytes, value.re);

  break; case TY::COMPLEX:
    if (type.size == 8)
      append_as(bytes, Complex<float>{static_cast<float>(value.re),
                                      static_cast<float>(value.im)});
    else
      append_as(bytes, Complex<double>{value.re, value.im});

  break; default: {
    auto integer = static_cast<s::int64_t>(value.integer);
    if (type.size == 1) append_as(bytes, static_cast<s::int8_t>(integer));
    else if (type.size == 2)
      append_as(bytes, static_cast<s::int16_t>(integer));
    else if (type.size == 4)
      append_as(bytes, static_cast<s::int32_t>(integer));
    else append_as(bytes, integer);
  }
  }
}

// The numeric or LOGICAL constant converted to type. The parser reports a
// value the type cannot hold only within its budget (ADR-023).
Constant Compiler::in_range(const Operand& operand, FunType type) const {
  const Constant& from = operand.value;
  bool fits = true;
  if (type.type == TY::INTEGER) {
    Int128 limit = Int128{1} << (8 * type.size - 1);
    if (operand.type.type == TY::INTEGER)
      fits = from.integer >= -limit and from.integer < limit;
    else
      fits = s::trunc(from.re) >= -static_cast<double>(limit) and
             s::trunc(from.re) < static_cast<double>(limit);
  }
  Constant to{};
  if (fits) to = convert_constant(from, operand.type, type);
  if ((s::isfinite(from.re) and not s::isfinite(to.re)) or
      (s::isfinite(from.im) and not s::isfinite(to.im)))
    fits = false;
  if (not fits)
    error("DATA value exceeds the range of " + type_text(type));
  return to;
}

// The size characters from offset on get a value only in part: in COMMON the
// others are blank whatever variables other units have there (gfortran).
void Compiler::blank_element(
    const DataItem& item,
    s::uint64_t offset,
    s::uint64_t size)
{
  if (item.written->area == NO_AREA) return;
  Area& area = mAreas[item.written->area];
  auto begin = static_cast<s::uint32_t>(offset - area.offset);
  auto end = static_cast<s::uint32_t>(begin + size);
  // neighbours make one range
  if (not area.edges.empty() and area.edges.back().kind == EG::PARTIAL) {
    s::uint32_t& last_begin = area.edges[area.edges.size() - 2].offset;
    s::uint32_t& last_end = area.edges.back().offset;
    if (begin <= last_end and end >= last_begin) {
      last_begin = s::min(last_begin, begin);
      last_end = s::max(last_end, end);
      return;
    }
  }
  count_record(0);
  area.edges.push_back(Edge{begin, 1, EG::PARTIAL});
  area.edges.push_back(Edge{end, -1, EG::PARTIAL});
}

// Counts a new record of size bytes, or, with none, a longer one.
void Compiler::count_record(s::uint64_t size, s::uint64_t records) {
  mRecords += records;
  if (mRecords > MAX_DATA_RECORDS)
    error("the values in DATA are too scattered: more than " +
          s::to_string(MAX_DATA_RECORDS) + " pieces");
  mDataBytes += size;
  if (mDataBytes > MAX_DATA_BYTES)
    error("the different values in DATA take more than " +
          s::to_string(MAX_DATA_BYTES) + " bytes");
}

// Adds count copies of the value in use, one after the other from offset on.
// Equal values at even distances make one run, different ones that follow
// each other too. Other patterns, such as the rows of a triangle, make one
// for each piece.
void Compiler::add_values(
    Written& written,
    s::uint64_t offset,
    s::uint64_t count)
{
  const s::string& bytes = mData.bytes;
  TY type = mData.type.type;
  s::uint64_t element = bytes.size();
  if (element == 0) return;
  Run* last = written.last == SIZE_MAX ? nullptr : &mRuns[written.last];
  if (last != nullptr and (last->type != type or last->element != element))
    last = nullptr;
  // it may be the next value of a run of different ones
  bool next = last != nullptr and not last->redundant and
              count * element <= DENSE_BYTES and last->stride == element and
              (last->count == 1 or last->count * element <= DENSE_BYTES) and
              offset == last->offset + last->count * last->bytes.size();
  // an implied DO may give an element the same value again
  if (last != nullptr and count == 1 and last->bytes == bytes and
      offset >= last->offset and
      (offset - last->offset) % last->stride == 0 and
      (offset - last->offset) / last->stride < last->count)
    return;
  bool zero = type != TY::CHARACTER and
              bytes.find_first_not_of('\0') == s::string::npos;
  bool fresh = offset >= written.end;
  bool redundant = zero and fresh and not next;
  if (not redundant)
    written.end = s::max(written.end, offset + count * element);
  if (last != nullptr and last->redundant == redundant and
      last->bytes == bytes) {
    s::uint64_t distance = offset > last->offset ? offset - last->offset
                                                 : last->offset - offset;
    s::uint64_t stride = last->count > 1 ? last->stride
                       : count > 1 ? element : distance;
    bool above = offset == last->offset + last->count * stride;
    if (stride >= element and (count == 1 or stride == element) and
        (above or offset + count * stride == last->offset)) {
      if (not above) last->offset = static_cast<s::uint32_t>(offset);
      last->stride = static_cast<s::uint32_t>(stride);
      last->count += static_cast<s::uint32_t>(count);
      return;
    }
  }
  if (next) {
    if (last->count > 1) {
      last->bytes = repeated_text(last->bytes, last->count);
      last->repeated = s::exchange(last->count, 1);
    }
    count_record(count * element, 0);
    bool same = last->bytes.ends_with(bytes);
    last->bytes += repeated_text(bytes, count);
    last->repeated = static_cast<s::uint32_t>(
        (same ? last->repeated : 0) + count);
    s::uint64_t tail = last->repeated * element;
    if (tail <= DENSE_BYTES or tail == last->bytes.size()) return;
    // many equal ones at the end are a run of their own
    offset = last->offset + last->bytes.size() - tail;
    count = last->repeated;
    last->bytes.resize(last->bytes.size() - tail);
    last->repeated = 0;
    fresh = last->fresh;
    redundant = zero and fresh;
    if (redundant) written.end = offset;
  }
  count_record(redundant ? 0 : element);
  written.last = mRuns.size();
  mRuns.push_back(Run{bytes, static_cast<s::uint32_t>(offset),
                      static_cast<s::uint32_t>(count),
                      static_cast<s::uint32_t>(element),
                      static_cast<s::uint32_t>(element), 1, written.area,
                      type, mLine, fresh, redundant});
}

// ------------------------------------------------------------------
// the chunk's initial data
// ------------------------------------------------------------------

// Two units may not give different values to one block: F77 allows only one
// BLOCK DATA for it. The same ones come from an INCLUDE file. gfortran keeps
// those of one unit.
void Compiler::keep_runs() {
  umap<s::uint32_t, s::vector<Run>> blocks;
  for (Run& run : mRuns) {
    if (run.area != NO_AREA) blocks[run.area].push_back(s::move(run));
    else if (not run.redundant) store_run(run);
  }
  mRuns.clear();
  mWritten.clear();
  for (auto& [index, runs] : blocks) {
    Area& area = mAreas[index];
    if (area.runs.empty()) {
      area.runs = s::move(runs);
      continue;
    }
    if (s::equal(runs.begin(), runs.end(), area.runs.begin(),
                 area.runs.end(), [](const Run& a, const Run& b) {
                   return a.same_data(b);
                 }))
      continue;
    mLine = runs.front().line;
    error("the COMMON block " + quoted(area.name) + " has other initial "
          "values at " + line_text(mMap, area.runs.front().line));
  }
}

void Compiler::store_run(const Run& run) {
  if (mChunk.data.size() + run.bytes.size() > UINT32_MAX)
    error("the program's initial data is too large");
  mChunk.initials.push_back(InitialData{
      run.offset, static_cast<s::uint32_t>(mChunk.data.size()),
      static_cast<s::uint32_t>(run.bytes.size()), run.count, run.stride,
      run.element, run.type});
  mChunk.data += run.bytes;
}

// The blocks' blanks, then their DATA. Zeros are needed where a block starts
// as blanks.
void Compiler::store_areas() {
  for (Area& area : mAreas) {
    if (area.offset == NO_CELLS) continue;
    auto blanks = store_blanks(area);
    for (const Run& run : area.runs) {
      s::uint64_t end = run.offset + s::uint64_t{run.stride} *
                        (run.count - 1) + run.bytes.size();
      auto after = s::partition_point(
          blanks.begin(), blanks.end(),
          [&](const auto& range) { return range.second <= run.offset; });
      if (not run.redundant or
          (after != blanks.end() and after->first < end))
        store_run(run);
    }
  }
}

// A CHARACTER variable without a value is blank, a numeric one 0: a block is
// blank where every unit that runs has CHARACTER variables, and in CHARACTER
// elements with a value for a part. Returns the ranges, in order.
s::vector<s::pair<s::uint32_t, s::uint32_t>> Compiler::store_blanks(
    Area& area)
{
  s::vector<s::pair<s::uint32_t, s::uint32_t>> ranges;
  s::sort(area.edges.begin(), area.edges.end(),
          [](const Edge& a, const Edge& b) { return a.offset < b.offset; });
  int texts = 0;
  int others = 0;
  int partial = 0;
  s::uint32_t start = area.offset;
  for (const Edge& edge : area.edges) {
    s::uint32_t end = area.offset + edge.offset;
    if (end > start and (partial > 0 or (texts > 0 and others == 0))) {
      if (not ranges.empty() and ranges.back().second == start)
        ranges.back().second = end;
      else
        ranges.emplace_back(start, end);
    }
    start = end;
    int& open = edge.kind == EG::TEXT ? texts
              : edge.kind == EG::OTHER ? others : partial;
    open += edge.change;
  }
  for (auto [begin, end] : ranges)
    store_run(Run{" ", begin, end - begin, 1, 1, 1, NO_AREA, TY::CHARACTER,
                  0, false, false});
  return ranges;
}

} // namespace f77i
