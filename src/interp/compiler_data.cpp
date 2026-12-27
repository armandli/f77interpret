#include <compiler.h>

#include <cassert>
#include <cmath>
#include <cstring>

#include <algorithm>
#include <numeric>
#include <utility>

#include <arith.h>
#include <array_layout.h>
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

constexpr auto ANY_AREA = [](const auto&) { return true; };

} // namespace

// ------------------------------------------------------------------
// COMMON
// ------------------------------------------------------------------

template <typename Work>
void Compiler::aside(Work work) {
  Chunk chunk = s::exchange(mChunk, Chunk{});
  auto constants = s::exchange(mConstants, {});
  auto names = s::exchange(mNames, {});
  auto products = s::exchange(mProducts, {});
  auto restore = [&] {
    mChunk = s::move(chunk);
    mConstants = s::move(constants);
    mNames = s::move(names);
    mProducts = s::move(products);
    mDepth = 0;
  };
  try {
    work();
  } catch (...) {
    restore();
    throw;
  }
  restore();
}

// Finds the size of each block, the largest any unit gives it, from the units
// from mFile[first] on: a unit that is compiled first places a block for all.
// What a unit does wrong is reported when it turns out to be needed.
void Compiler::measure_areas(s::size_t first) {
  s::vector<s::uint32_t> places;
  for (const Area& area : mAreas)
    places.push_back(area.offset);
  for (s::size_t i = first; i < mFile.size(); ++i) {
    if (not mFile[i].commons) continue;
    open_unit(mFile[i]);
    aside([this] {
      try {
        lay_out_areas();
      } catch (const compile_error&) {
        mTasks.clear();
        mOperands.clear();
        mDecisions.clear();
        mElements.clear();
      }
    });
    // a bound may have asked for the size of a variable in one
    places.resize(mAreas.size(), NO_CELLS);
    for (s::size_t area = 0; area < mAreas.size(); ++area)
      mAreas[area].offset = places[area];
  }
}

// Whether body has a COMMON statement for a block that is wanted.
template <typename Wanted>
bool Compiler::uses_common(const CmpStmt& body, Wanted wanted) const {
  return s::ranges::any_of(body.stmts, [&](const ASTNode* node) {
    auto* common = dynamic_cast<const Common*>(node);
    if (common == nullptr) return false;
    auto it = mAreaNames.find("/" + SymbolTable::key(common->name) + "/");
    return it != mAreaNames.end() and wanted(mAreas[it->second]);
  });
}

// Whether the list, of a unit that does not run, gives values to a block, or
// an EQUIVALENCE group, that is wanted.
template <typename Wanted>
bool Compiler::initializes(const Data& list, Wanted wanted) {
  mLine = list.line;
  s::vector<const ASTNode*> nodes(list.variables.begin(),
                                  list.variables.end());
  while (not nodes.empty()) {
    const ASTNode* node = nodes.back();
    nodes.pop_back();
    if (auto* loop = dynamic_cast<const ImpliedDo*>(node)) {
      nodes.insert(nodes.end(), loop->items.begin(), loop->items.end());
      continue;
    }
    s::optional<Member> member =
        area_member(SymbolTable::key(item_variable(node).name));
    if (member and wanted(mAreas[member->area])) return true;
  }
  return false;
}

// The new definitions of a session, from mFile[first] on, may not give values
// to blocks that are in use, unless these started with them.
void Compiler::check_late_data(s::size_t first) {
  for (s::size_t i = first; i < mFile.size(); ++i) {
    if (not mFile[i].commons or
        not uses_common(*mFile[i].body, [](const Area& area) {
          return area.offset != NO_CELLS;
        }))
      continue;
    s::vector<const Data*> lists = data_lists(*mFile[i].body);
    if (lists.empty()) continue;
    open_unit(mFile[i]);
    mUnit.compares = true;
    // only what is stored counts for the limits
    s::uint64_t records = s::exchange(mRecords, 0);
    s::uint64_t bytes = s::exchange(mDataBytes, 0);
    s::uint64_t shared = s::exchange(mSharedSteps, 0);
    aside([&] {
      if (s::ranges::any_of(lists, [this](const Data* list) {
            return initializes(*list, ANY_AREA);
          }))
        initialize_unit();
    });
    mRecords = records;
    mDataBytes = bytes;
    mSharedSteps = shared;
  }
}

// Gives the names in the unit's COMMON blocks and EQUIVALENCE groups their
// places. Those of a group in no block are only needed where the unit runs.
void Compiler::lay_out_areas() {
  int line = mLine;
  mUnit.laid_out = true;
  mUnit.laying_out = true;
  // the bounds of its arrays may use them
  if (not mUnit.runs)
    for (const ASTNode* node : mUnit.source.body->stmts)
      if (auto* param = dynamic_cast<const Param*>(node)) define_param(*param);
  StorageLayout layout;
  s::vector<int> lines;       // of the names
  KeyMap<s::uint32_t> names;
  s::vector<s::uint32_t> blocks;      // indexes into mAreas
  auto id = [&](s::string_view variable) {
    auto [it, inserted] = names.try_emplace(SymbolTable::key(variable), 0);
    if (inserted) {
      auto sym = mUnit.symbols->find(it->first);
      FunType type = mUnit.symbols->type_of(it->first);
      check_type(type);
      it->second = layout.add_name(
          it->first,
          sym->get().is_array()
              ? array_shape(it->first, type, *sym->get().dims).extent
              : type.size,
          storage_alignment(type));
      lines.push_back(mLine);
    }
    return it->second;
  };
  KeyMap<s::uint32_t> block_ids;
  for (const ASTNode* node : mUnit.source.body->stmts) {
    auto* common = dynamic_cast<const Common*>(node);
    if (common == nullptr) continue;
    mLine = common->line;
    auto [it, inserted] = block_ids.try_emplace(SymbolTable::key(common->name),
                                                0);
    if (inserted) {
      it->second = layout.add_block(common->name);
      s::string name = "/" + it->first + "/";
      auto area = mAreaNames.try_emplace(
          name, static_cast<s::uint32_t>(mAreas.size())).first;
      if (area->second == mAreas.size())
        mAreas.push_back(Area{name, 0});
      blocks.push_back(area->second);
    }
    for (s::string_view variable : common->variables)
      layout.add_member(it->second, id(variable));
  }
  s::vector<int> group_lines;
  for (const ASTNode* node : mUnit.source.body->stmts) {
    auto* group = dynamic_cast<const Equivalence*>(node);
    if (group == nullptr) continue;
    // only the first group of a statement has its line
    if (group->line != 0) mLine = group->line;
    group_lines.push_back(mLine);
    layout.add_group();
    for (const ASTNode* item : group->items)
      layout.add_item(id(item_variable(item).name), item_offset(item));
  }
  mUnit.equivalences = not group_lines.empty();
  if (auto error = layout.lay_out()) {
    if (error->group != StorageLayout::NONE) mLine = group_lines[error->group];
    this->error(not error->message.empty()
                    ? error->message
                    : "the storage of COMMON and EQUIVALENCE exceeds the "
                      "limit of " + s::to_string(MAX_STORAGE) +
                      " bytes for a program");
  }
  add_areas(layout, blocks, lines);
  // a shape that a bound asked for has no place yet
  for (const s::string& name : mUnit.unplaced)
    mUnit.cells.erase(name);
  mUnit.unplaced.clear();
  mUnit.laying_out = false;
  mLine = line;
}

// The bytes between the start of the variable of an EQUIVALENCE item and the
// item. A subscript may be outside the bounds (gfortran warns only).
s::int64_t Compiler::item_offset(const ASTNode* item) {
  auto* part = dynamic_cast<const Substring*>(item);
  auto* element = dynamic_cast<const Indexing*>(
      part != nullptr ? part->target : item);
  const Var& variable = item_variable(item);
  Int128 offset = 0;
  if (part != nullptr and part->first != nullptr)
    offset = bound_value(part->first, variable.name) - 1;
  if (element != nullptr) {
    ArrayDesc array = array_shape(
        variable.name, mUnit.symbols->type_of(variable.name),
        *mUnit.symbols->find(variable.name)->get().dims);
    const s::vector<ASTNode*>& indexes = element->indexes->indexes;
    // far below 2**127: a stride is at most MAX_STORAGE
    for (s::size_t i = 0; i < indexes.size(); ++i)
      offset += (bound_value(indexes[i], variable.name) -
                 array.dims[i].lower) * array.dims[i].stride;
  }
  if (offset > MAX_STORAGE or offset < -Int128{MAX_STORAGE})
    error("an item of EQUIVALENCE is too far from the start of " +
          quoted(variable.name));
  return static_cast<s::int64_t>(offset);
}

// Notes the places in the layout, whose blocks have the indexes blocks in
// mAreas; lines are those of the statements that name its variables first.
void Compiler::add_areas(
    const StorageLayout& layout,
    const s::vector<s::uint32_t>& blocks,
    const s::vector<int>& lines)
{
  const s::vector<s::int64_t>& sizes = layout.sizes();
  s::vector<s::uint32_t> areas = blocks;
  areas.resize(sizes.size(), NO_AREA);
  for (s::uint32_t id = 0; id < lines.size(); ++id) {
    const StorageLayout::Name& name = layout.name(id);
    s::uint32_t& index = areas[name.area];
    bool block = name.area < blocks.size();
    if (not block and not mUnit.runs) continue;
    if (index == NO_AREA) {
      index = static_cast<s::uint32_t>(mAreas.size());
      mAreas.push_back(Area{"EQUIVALENCE " + s::string(name.text), 0});
    }
    Area& area = mAreas[index];
    mLine = lines[id];
    if (name.offset + name.size > s::int64_t{MAX_STORAGE})
      error("the storage of " + (block ? "the COMMON block " + quoted(area.name)
                                       : area.name) +
            " exceeds the limit of " + s::to_string(MAX_STORAGE) +
            " bytes for a program");
    auto size = static_cast<s::uint64_t>(sizes[name.area]);
    mUnit.area_sizes[index] = size;
    if (size > area.size) {
      touch(index);
      area.size = size;
    }
    auto offset = static_cast<s::uint32_t>(name.offset);
    mUnit.members.emplace(name.text, Member{index, offset});
    if (not mUnit.runs) continue;
    // unless the unit was measured before (define_units)
    if (area.offset != NO_CELLS and size > area.room)
      error("the COMMON block " + quoted(area.name) + " has only " +
            s::to_string(area.room) + " bytes");
    auto end = offset + static_cast<s::uint32_t>(name.size);
    offset = s::max(offset, area.settled);
    if (offset >= end) continue;
    touch(index);
    EG kind = mUnit.symbols->type_of(name.text).type == TY::CHARACTER
        ? EG::TEXT : EG::OTHER;
    area.edges.push_back(Edge{offset, 1, kind});
    area.edges.push_back(Edge{end, -1, kind});
  }
}

// The place of a name, a key, in COMMON or EQUIVALENCE; without an area while
// they are laid out.
s::optional<Compiler::Member> Compiler::area_member(s::string_view name) {
  auto sym = mUnit.symbols->find(name);
  if (not sym or not (sym->get().in_common or sym->get().equivalenced))
    return s::nullopt;
  if (mUnit.laying_out) {
    mUnit.unplaced.emplace_back(name);
    return Member{NO_AREA, 0};
  }
  if (not mUnit.laid_out) lay_out_areas();
  auto it = mUnit.members.find(name);
  if (it == mUnit.members.end()) return s::nullopt;
  return it->second;
}

// Where the block is, which its first use places.
s::uint32_t Compiler::area_offset(s::uint32_t index) {
  Area& area = mAreas[index];
  if (area.offset == NO_CELLS) {
    touch(index);
    if (mSession != nullptr) mSession->undo.placed = true;
    area.room = area.size;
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
s::vector<const Data*> Compiler::data_lists(
    const CmpStmt& body,
    s::size_t first)
{
  s::vector<const Data*> out;
  s::vector<s::pair<const s::vector<ASTNode*>*, s::size_t>> open{
      {&body.stmts, first}};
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

// The DATA of the unit just compiled, in the statements from first on. Of two
// values for an element the first in the source counts, but the last within
// one list (gfortran).
void Compiler::initialize_unit(s::size_t first) {
  initialize_lists(data_lists(*mUnit.source.body, first));
  keep_runs();
}

void Compiler::initialize_lists(const s::vector<const Data*>& lists) {
  for (s::size_t i = lists.size(); i-- > 0;) {
    const Data* list = lists[i];
    if (mSession == nullptr or mSession->evaluated.insert(list).second) {
      if (mSession != nullptr) mSession->undo.evaluated.push_back(list);
      initialize(*list);
      continue;
    }
    // again, for another block: its steps count once
    s::uint64_t steps = s::exchange(mDataSteps, 0);
    initialize(*list);
    mDataSteps = steps;
  }
}

// BLOCK DATA, and the DATA of units nothing calls, also give values to the
// blocks the program uses (gfortran). In a session only to those that got
// their place in this block of input: earlier ones have their values, and
// later ones get them then. Lists that have none for them are left out.
void Compiler::initialize_others() {
  auto is_new = [](const Area& area) {
    return area.offset != NO_CELLS and not area.stored;
  };
  for (const Source& source : mFile) {
    if (not source.commons or source.dropped) continue;
    if (source.parameters == nullptr) {
      if (dynamic_cast<const BlockData*>(source.node) == nullptr) continue;
    } else {
      s::uint32_t unit = mProcedures.find(SymbolTable::key(source.name))
                             ->second.unit;
      bool stale = mSession != nullptr and mSession->stale.contains(unit);
      if (unit != NO_CELLS and not stale) continue;
    }
    if (not uses_common(*source.body, is_new)) continue;
    s::vector<const Data*> lists = data_lists(*source.body);
    if (lists.empty()) continue;
    open_unit(source);
    if (mSession != nullptr)
      s::erase_if(lists, [&](const Data* list) {
        return not initializes(*list, is_new);
      });
    if (s::ranges::none_of(lists, [this](const Data* list) {
          return initializes(*list, ANY_AREA);
        }))
      continue;
    initialize_lists(lists);
    keep_runs();
  }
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
                  0, NO_VARIABLE,
                  static_cast<s::uint32_t>(mData.ends.size()), 0, DK::LOOP};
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
  DataItem item{node, Cell{type, 0, 0, SCALAR, NO_REF}, 1, NO_VARIABLE,
                static_cast<s::uint32_t>(mData.ends.size()), 0,
                array ? DK::ARRAY : DK::ELEMENT};
  // gfortran: "Rank mismatch in array reference"
  if (element != nullptr) {
    s::size_t rank = sym->get().is_array() ? sym->get().dims->size() : 0;
    if (element->indexes->indexes.size() != rank)
      error("the array " + quoted(key) + " has " + s::to_string(rank) +
            " dimensions");
  }
  // DATA of what the program does not use is not looked at further; in the
  // main program of a session a later block may use it
  bool needed = in_main() or mUnit.cells.contains(key);
  if (in_main() and is_placed_before(key))
    error("DATA comes too late for " + quoted(key) + ", which has a value "
          "since an earlier block");
  s::optional<Member> member = area_member(key);
  // an unused EQUIVALENCE group may have conflicting values, too; a COMMON
  // block that an earlier block of a session stored has those of this unit
  // already, or check_late_data compares them
  if (member) {
    const Area& area = mAreas[member->area];
    needed = area.stored ? mUnit.compares
                         : mUnit.runs or area.offset != NO_CELLS;
  }
  // the number of elements of a section is that of the values it takes
  bool section = is_section(node);
  if (section) {
    item.link = static_cast<s::uint32_t>(mData.shapes.size());
    mData.shapes.push_back(array_shape(key, type, *sym->get().dims).dims);
    const s::vector<ASTNode*>& indexes = element->indexes->indexes;
    s::uint32_t vectors = vectors_of(*element).dims;
    for (s::size_t i = 0; i < indexes.size(); ++i) {
      if ((vectors >> i & 1) != 0) {
        add_index(nullptr, static_cast<s::int64_t>(mData.vectors.size()));
        mData.vectors.push_back(data_vector(indexes[i]));
        continue;
      }
      auto* triplet = dynamic_cast<const Triplet*>(indexes[i]);
      if (triplet == nullptr) {
        add_index(indexes[i], 0);
        continue;
      }
      const ArrayDim dim = mData.shapes.back()[i];
      add_index(triplet->first, dim.lower);
      add_index(triplet->last, dim.upper);
      add_index(triplet->step, 1);
    }
  }
  if (needed) {
    item.cell = cell(key, type);
    auto [it, inserted] = mWrittenNames.try_emplace(
        mUnit.cells.find(key)->first,
        static_cast<s::uint32_t>(mWritten.size()));
    if (inserted)
      mWritten.push_back(Written{it->first, SIZE_MAX, 0,
                                 member ? member->area : NO_AREA});
    item.written = it->second;
    if (array) item.count = mChunk.arrays[item.cell.array].count;
    if (element != nullptr and not section)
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
  // a REAL subscript is computed as a whole and truncated
  if (node == nullptr) {
    mData.ops.push_back(IndexOp{missing, IK::CONSTANT});
  } else if (type_of(node).type != TY::INTEGER) {
    check_subscript(node);
    if (uses_loop(node)) add_call(node);
    else mData.ops.push_back(IndexOp{data_integer(node), IK::CONSTANT});
    node = nullptr;
  }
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
    } else if ((dynamic_cast<const Call*>(next) != nullptr or
                dynamic_cast<const Indexing*>(next) != nullptr) and
               uses_loop(next)) {
      add_call(next);
    } else {
      mData.ops.push_back(index_leaf(next));
    }
  }
  s::reverse(mData.ops.begin() + start, mData.ops.end());
  mData.ends.push_back(mData.ops.size());
}

// Whether root has a variable of an implied DO around the item.
bool Compiler::uses_loop(const ASTNode* root) const {
  s::vector<const ASTNode*> nodes{root};
  while (not nodes.empty()) {
    const ASTNode* node = nodes.back();
    nodes.pop_back();
    if (node == nullptr) continue;
    if (auto* var = dynamic_cast<const Var*>(node))
      for (const auto& [variable, item] : mData.open)
        if (same_name(variable, var->name)) return true;
    s::vector<const ASTNode*> parts = operands(node);
    nodes.insert(nodes.end(), parts.begin(), parts.end());
  }
  return false;
}

// Adds node, to be computed for each trip.
void Compiler::add_call(const ASTNode* node) {
  mData.ops.push_back(IndexOp{static_cast<s::int64_t>(mData.calls.size()),
                              IK::CALL});
  mData.calls.push_back(DataCall{node, {}});
  for (const auto& [variable, item] : mData.open)
    mData.calls.back().loops.push_back(variable);
}

// The values of index, a vector subscript, which are the same for all trips.
s::vector<s::int64_t> Compiler::data_vector(const ASTNode* index) {
  check_vector(index);
  s::optional<ConstantArray> array;
  try {
    array = constant_array(*index, data_env(), FunType(TY::INTEGER, 8));
  } catch (const compile_error& e) {
    error(e.what());
  }
  if (not array) error("a vector subscript in a DATA list must be constant");
  return integers_in(*array);
}

// What constant_value needs to know of the unit and of the implied DOs.
ConstantEnv Compiler::data_env() {
  return ConstantEnv{
      *mUnit.symbols,
      [this](const ASTNode* bound) -> s::optional<long long> {
        if (bound == nullptr) return 1;
        Operand value = compile_expr(bound);
        drop(value);
        if (value.kind != OK::CONSTANT) return s::nullopt;
        return static_cast<long long>(value.value.integer);
      },
      [this](s::string_view name) -> s::optional<long long> {
        if (mData.active == nullptr) return s::nullopt;
        s::optional<Constant> value = loop_value(name);
        if (not value) return s::nullopt;
        return static_cast<long long>(value->integer);
      }};
}

// The value of an expression in which visit() finds those of the variables of
// the implied DOs.
s::int64_t Compiler::call_value(const DataCall& call) {
  s::size_t text = mChunk.text.size();
  mData.active = &call;
  s::int64_t value = data_integer(call.node);
  mData.active = nullptr;
  mChunk.text.resize(text);
  return value;
}

s::int64_t Compiler::data_integer(const ASTNode* node) {
  Operand operand = compile_expr(node);
  // SIZE(A(1:I))
  if (operand.kind != OK::CONSTANT and mData.active != nullptr) {
    try {
      auto value = constant_value(*node, data_env());
      drop(operand);
      if (value)
        operand = Operand{known_constant(*value), value->type, operand.code,
                          operand.depth, OK::CONSTANT, false};
    } catch (const compile_error& e) {
      error(e.what());
    }
  }
  FunType type = operand.type;
  auto* call = dynamic_cast<const Call*>(node);
  if (operand.kind != OK::CONSTANT or
      (call != nullptr and not is_numeric(type.type)))
    unsupported((call != nullptr ? "a reference to the function " +
                                   quoted(call->name)
                                 : s::string("this kind of expression")) +
                " in a DATA list");
  if (type.type != TY::INTEGER) {
    mOperands.push_back(operand);
    convert_top(FunType(TY::INTEGER, 8));
    operand = pop_operand();
  }
  drop(operand);
  return static_cast<s::int64_t>(operand.value.integer);
}

s::optional<Constant> Compiler::loop_value(s::string_view name) const {
  const s::vector<s::string_view>& loops = mData.active->loops;
  for (s::size_t i = loops.size(); i-- > 0;)
    if (same_name(loops[i], name))
      return Constant{.integer = mData.loops[i].value};
  return s::nullopt;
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
  } else if (dynamic_cast<const Call*>(node) != nullptr or
             dynamic_cast<const Indexing*>(node) != nullptr) {
    value = data_integer(node);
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
    if (op.kind == IK::CALL) {
      stack.push_back(call_value(mData.calls[static_cast<s::size_t>(
          op.value)]));
      continue;
    }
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
  count_steps(s::min<Int128>(trips, MAX_DATA_STEPS + 1) * (item.link - at),
              "implied DOs");
  mData.loops.push_back(
      DataLoop{first, step, static_cast<s::uint64_t>(trips - 1)});
  return true;
}

void Compiler::count_steps(Int128 steps, s::string_view what) {
  if (steps > MAX_DATA_STEPS - mDataSteps)
    error("the " + s::string(what) + " in DATA take more than " +
          s::to_string(MAX_DATA_STEPS) + " steps");
  mDataSteps += static_cast<s::uint64_t>(steps);
}

// The bytes from the start of the array to where the subscript of dimension
// dim is.
s::uint64_t Compiler::subscript_offset(
    const DataItem& item,
    const ArrayDim& dim,
    s::int64_t subscript) const
{
  Slot steps = static_cast<Slot>(subscript) - static_cast<Slot>(dim.lower);
  if (steps >= dim.extent)
    error("the subscript " + s::to_string(subscript) + " of " +
          quoted(item_variable(item.node).name) +
          " in a DATA list is outside " + s::to_string(dim.lower) + ":" +
          s::to_string(dim.upper));
  return steps * dim.stride;
}

void Compiler::assign_element(const DataItem& item) {
  if (is_section(item.node)) return assign_section(item);
  if (item.written == NO_VARIABLE)
    return assign(item, 0, item.cell.type, 1);
  s::uint64_t offset = item.cell.offset;
  s::size_t index = item.index;
  if (item.cell.array != SCALAR) {
    const ArrayDesc& array = mChunk.arrays[item.cell.array];
    for (const ArrayDim& dim : array.dims)
      offset += subscript_offset(item, dim, index_value(index++));
  }
  assign_part(item, offset, index);
}

void Compiler::assign_section(const DataItem& item) {
  // the dimensions along which the section goes
  struct Line {
    s::uint64_t offset() const {
      return places.empty() ? next * stride : places[next];
    }

    s::uint64_t count;
    s::uint64_t stride;
    s::vector<s::uint64_t> places{};  // of a vector subscript: the offsets
    s::uint64_t next = 0;     // element of it, from 0
  };
  s::uint32_t vectors = vectors_of(indexing_of(item.node)).dims;
  s::vector<Line> lines;
  const s::vector<ArrayDim>& dims = mData.shapes[item.link];
  const Indexing& element = indexing_of(item.node);
  s::uint64_t start = item.cell.offset;
  s::size_t index = item.index;
  bool empty = false;
  for (s::size_t i = 0; i < dims.size() and not empty; ++i) {
    if ((vectors >> i & 1) != 0) {
      const s::vector<s::int64_t>& values =
          mData.vectors[static_cast<s::size_t>(index_value(index++))];
      Line line{values.size(), 0};
      for (s::int64_t subscript : values)
        line.places.push_back(subscript_offset(item, dims[i], subscript));
      empty = values.empty();
      lines.push_back(s::move(line));
    } else if (is_triplet(element.indexes->indexes[i])) {
      s::int64_t step = index_value(index + 2);
      if (step == 0) error("the stride of a section in a DATA list is zero");
      s::uint64_t count =
          subscript_count(index_value(index), index_value(index + 1), step);
      empty = count == 0;
      index += 3;
      lines.push_back(
          Line{count, dims[i].stride * static_cast<s::uint64_t>(step)});
    } else {
      ++index;
    }
  }
  if (empty) return;
  // no more elements than the array has, if both ends are in it
  index = item.index;
  s::size_t line = 0;
  for (s::size_t i = 0; i < dims.size(); ++i) {
    if ((vectors >> i & 1) != 0) {
      ++index;
      ++line;
      continue;
    }
    s::int64_t first = index_value(index);
    start += subscript_offset(item, dims[i], first);
    if (is_triplet(element.indexes->indexes[i])) {
      auto step = static_cast<s::uint64_t>(index_value(index + 2));
      subscript_offset(
          item, dims[i],
          static_cast<s::int64_t>(static_cast<s::uint64_t>(first) +
                                  (lines[line++].count - 1) * step));
      index += 3;
    } else {
      ++index;
    }
  }
  // elements that follow each other take their values at once
  FunType type = item.cell.type;
  s::uint64_t dense = 1;
  if (lines.front().places.empty() and lines.front().stride == type.size and
      dynamic_cast<const Substring*>(item.node) == nullptr)
    dense = s::exchange(lines.front().count, 1);
  // of a vector subscript there may be more than the array has elements
  s::uint64_t steps = 1;
  for (const Line& along : lines)
    if (__builtin_mul_overflow(steps, along.count, &steps)) steps = UINT64_MAX;
  count_steps(steps, "sections");
  while (true) {
    s::uint64_t offset = start;
    for (const Line& along : lines)
      offset += along.offset();
    if (dense != 1) assign(item, offset, type, dense);
    else assign_part(item, offset, index);
    s::size_t next = 0;
    while (next < lines.size() and ++lines[next].next == lines[next].count)
      lines[next++].next = 0;
    if (next == lines.size()) return;
  }
}

// Gives a value to the element at offset, or, if the item has a substring,
// whose bounds are the expressions from index on, to a part of it.
void Compiler::assign_part(
    const DataItem& item,
    s::uint64_t offset,
    s::size_t index)
{
  FunType type = item.cell.type;
  if (item.written == NO_VARIABLE) return assign(item, 0, type, 1);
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
    if (item.written != NO_VARIABLE) {
      convert_value(type);
      add_values(item.written, offset, taken);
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
      value = in_range(operand, type, "DATA");
    }
  }
  append_value(bytes, value, type);
}

// The numeric or LOGICAL constant converted to type. The parser reports a
// value the type cannot hold only within its budget (ADR-023).
Constant Compiler::in_range(
    const Operand& operand,
    FunType type,
    s::string_view what) const
{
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
    error(s::string(what) + " value exceeds the range of " + type_text(type));
  return to;
}

// The size characters from offset on get a value only in part: in COMMON the
// others are blank whatever variables other units have there (gfortran).
void Compiler::blank_element(
    const DataItem& item,
    s::uint64_t offset,
    s::uint64_t size)
{
  s::uint32_t index = mWritten[item.written].area;
  if (index == NO_AREA) return;
  touch(index);
  Area& area = mAreas[index];
  auto begin = static_cast<s::uint32_t>(offset - area.offset);
  auto end = static_cast<s::uint32_t>(begin + size);
  if (mUnit.equivalences) {
    if (not mPartials.empty() and
        mPartials.back().variable == item.written and
        mPartials.back().end == offset) {
      mPartials.back().end += static_cast<s::uint32_t>(size);
    } else {
      count_record(0);
      mPartials.push_back(Partial{item.written,
                                  static_cast<s::uint32_t>(offset),
                                  static_cast<s::uint32_t>(offset + size)});
    }
  }
  if (area.stored) return;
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
    s::uint32_t variable,
    s::uint64_t offset,
    s::uint64_t count)
{
  Written& written = mWritten[variable];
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
                      variable, type, mLine, fresh, redundant});
}

// ------------------------------------------------------------------
// values of variables that share storage
// ------------------------------------------------------------------

// Whether one of the run's copies has bytes in begin up to end.
bool Compiler::Run::touches(s::uint64_t begin, s::uint64_t end) const {
  if (offset >= end or this->end() <= begin) return false;
  if (count == 1 or offset >= begin) return true;
  s::uint64_t copy = offset + (begin - offset) / stride * stride;
  // this->end() > begin: if the copy ends before begin there is a next one
  return copy + bytes.size() > begin or copy + stride < end;
}

// Different initial values for one byte through two names are an error
// (gfortran: Overlapping unequal initializers in EQUIVALENCE); of those for
// one variable the last run counts. Goes through the storage in windows and
// looks only into those with values of several variables.
void Compiler::check_shared(s::span<const Run> runs) {
  s::vector<Run> blanks;
  for (const Partial& p : mPartials)
    blanks.push_back(Run{" ", p.begin, p.end - p.begin, 1, 1, 1, NO_AREA,
                         p.variable, TY::CHARACTER, 0, false, false});
  // by variable, blanks below its values
  s::vector<const Run*> order;
  for (const Run& run : blanks)
    order.push_back(&run);
  for (const Run& run : runs)
    if (run.area != NO_AREA) order.push_back(&run);
  s::ranges::stable_sort(order, {}, &Run::variable);
  if (order.empty() or order.front()->variable == order.back()->variable)
    return;
  s::vector<s::uint32_t> starts(order.size());        // indexes into order
  s::iota(starts.begin(), starts.end(), 0U);
  s::ranges::sort(starts, {}, [&](s::uint32_t i) { return order[i]->offset; });

  SharedWindow window;
  s::vector<s::uint32_t> active;      // that end after the window's begin
  s::vector<s::uint32_t> hits;
  auto next = starts.begin();
  for (s::uint64_t begin = 0;; begin += SharedWindow::SIZE) {
    s::erase_if(active, [&](s::uint32_t i) {
      return order[i]->end() <= begin;
    });
    auto several = [&](const s::vector<s::uint32_t>& of) {
      return s::ranges::any_of(of, [&](s::uint32_t i) {
        return order[i]->variable != order[of.front()]->variable;
      });
    };
    if (not several(active)) {
      if (next == starts.end()) return;
      s::uint64_t offset = order[*next]->offset;
      begin = s::max(begin, offset - offset % SharedWindow::SIZE);
    }
    s::uint64_t end = begin + SharedWindow::SIZE;
    for (; next != starts.end() and order[*next]->offset < end; ++next)
      active.push_back(*next);
    count_shared(active.size());
    hits.clear();
    s::ranges::copy_if(active, s::back_inserter(hits), [&](s::uint32_t i) {
      return order[i]->touches(begin, end);
    });
    if (not several(hits)) continue;
    s::ranges::sort(hits);
    window.begin = begin;
    check_window(window, order, hits);
  }
}

void Compiler::count_shared(s::uint64_t steps) {
  mSharedSteps += steps;
  if (mSharedSteps > MAX_DATA_STEPS)
    error("the DATA values of variables that share storage take more than " +
          s::to_string(MAX_DATA_STEPS) + " steps to compare");
}

// Compares the values of the runs hits, in order, in the window.
void Compiler::check_window(
    SharedWindow& window,
    const s::vector<const Run*>& order,
    const s::vector<s::uint32_t>& hits)
{
  using Byte = SharedWindow::Byte;
  // each(byte, value) for the bytes of the run in the window
  auto for_bytes = [&](const Run& run, s::vector<Byte>& bytes, auto each) {
    s::uint64_t limit = window.begin + SharedWindow::SIZE;
    s::uint64_t from = s::max<s::uint64_t>(window.begin, run.offset);
    // a single one may be longer than the stride
    s::uint64_t i = run.count == 1 ? 0 : (from - run.offset) / run.stride;
    for (; i < run.count; ++i) {
      s::uint64_t copy = run.offset + i * run.stride;
      if (copy >= limit) break;
      s::uint64_t begin = s::max(copy, from);
      s::uint64_t end = s::min(copy + run.bytes.size(), limit);
      if (begin >= end) continue;
      count_shared(end - begin);
      Byte* to = bytes.data() + (begin - window.begin);
      const char* text = run.bytes.data() + (begin - copy);
      for (s::uint64_t p = 0; p < end - begin; ++p)
        each(to[p], text[p]);
    }
  };
  // what earlier windows left has a smaller mark
  const s::uint32_t mark = window.mark + 1;
  for (auto first = hits.begin(); first != hits.end();) {
    s::uint32_t variable = order[*first]->variable;
    auto end = s::find_if(first, hits.end(), [&](s::uint32_t i) {
      return order[i]->variable != variable;
    });
    ++window.mark;
    for (auto i = first; i != end; ++i)
      for_bytes(*order[*i], window.next, [&](Byte& byte, char value) {
        byte = Byte{window.mark, variable, value};
      });
    for (auto i = first; i != end; ++i)
      for_bytes(*order[*i], window.next, [&](Byte& own, char) {
        Byte& byte = window.bytes[static_cast<s::size_t>(
            &own - window.next.data())];
        if (byte.mark >= mark and byte.value != own.value) {
          if (order[*i]->line != 0) mLine = order[*i]->line;
          error("DATA gives " + quoted(mWritten[byte.variable].name) +
                " and " + quoted(mWritten[variable].name) + ", which share "
                "storage, different values");
        }
        byte = own;
      });
    first = end;
  }
}

// ------------------------------------------------------------------
// the chunk's initial data
// ------------------------------------------------------------------

// Two units may not give different values to one block: F77 allows only one
// BLOCK DATA for it. The same ones come from an INCLUDE file. gfortran keeps
// those of one unit.
void Compiler::keep_runs() {
  if (mUnit.equivalences) check_shared(mRuns);
  umap<s::uint32_t, s::vector<Run>> blocks;
  for (Run& run : mRuns) {
    if (run.area != NO_AREA) blocks[run.area].push_back(s::move(run));
    else if (not run.redundant) store_run(run);
  }
  mRuns.clear();
  mWritten.clear();
  mWrittenNames.clear();
  mPartials.clear();
  for (auto& [index, runs] : blocks) {
    Area& area = mAreas[index];
    if (area.runs.empty() and not area.stored) {
      touch(index);
      area.runs = s::move(runs);
      continue;
    }
    if (s::equal(runs.begin(), runs.end(), area.runs.begin(),
                 area.runs.end(), [](const Run& a, const Run& b) {
                   return a.same_data(b);
                 }))
      continue;
    mLine = runs.front().line;
    if (area.stored)
      error("DATA comes too late for the COMMON block " + quoted(area.name) +
            ", which an earlier block uses");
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

// The block's blanks, then its DATA. Zeros are needed where it starts as
// blanks. For one that a session has stored only what units have added to it.
void Compiler::store_area(Area& area) {
  auto blanks = store_blanks(area);
  if (not area.edges.empty())
    area.settled = s::max(area.settled, area.edges.back().offset);
  area.edges.clear();
  if (s::exchange(area.stored, true)) return;
  for (const Run& run : area.runs) {
    // a later unit's blanks do not go over it
    area.settled = s::max(
        area.settled, static_cast<s::uint32_t>(run.end() - area.offset));
    auto after = s::partition_point(
        blanks.begin(), blanks.end(),
        [&](const auto& range) { return range.second <= run.offset; });
    if (not run.redundant or
        (after != blanks.end() and after->first < run.end()))
      store_run(run);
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
    store_run(Run{" ", begin, end - begin, 1, 1, 1, NO_AREA, NO_VARIABLE,
                  TY::CHARACTER, 0, false, false});
  return ranges;
}

} // namespace f77i
