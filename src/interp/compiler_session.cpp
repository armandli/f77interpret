#include <compiler.h>

#include <cassert>

#include <algorithm>
#include <utility>

// The blocks of an interactive session (ADR-057): each adds to the chunk, and
// one that fails leaves nothing behind.

namespace f77i {

namespace {

// The places of the alternate returns in a list of dummies.
s::vector<s::size_t> stars(const s::vector<s::string_view>& parameters) {
  s::vector<s::size_t> out;
  for (s::size_t i = 0; i < parameters.size(); ++i)
    if (parameters[i] == "*") out.push_back(i);
  return out;
}

} // namespace

void Compiler::begin_session(s::uint64_t storage) {
  mStorageLimit = s::min(storage, MAX_STORAGE);
  mSession = s::make_unique<Session>();
}

void Compiler::define_units(
    const s::vector<const ASTNode*>& units,
    const Prog& main)
{
  begin_block();
  s::size_t first = mFile.size();
  try {
    for (const ASTNode* unit : units)
      add_definition(unit_source(unit));
    measure_areas(first);
    if (not mChunk.units.empty()) {
      check_late_data(first);
      grow_areas();
      raise_rooms();
    }
  } catch (...) {
    undo_block();
    throw;
  }
  finish_block();
  if (not mChunk.units.empty()) return;
  bool values = s::any_of(
      mFile.begin() + static_cast<s::ptrdiff_t>(first), mFile.end(),
      [](const Source& source) {
        return source.commons and not data_lists(*source.body).empty();
      });
  if (not values) return;
  // nothing has run: whether the values fit in is known from a trial
  Undo definitions = s::move(mSession->undo);
  begin_block();
  // its code is not kept: no need to compile it again with polls
  bool polls = s::exchange(mPolls, true);
  try {
    compile_statements(main);
    mPolls = polls;
  } catch (...) {
    mPolls = polls;
    undo_block();
    mSession->undo = s::move(definitions);
    undo_block();
    throw;
  }
  undo_block();
}

s::optional<s::uint32_t> Compiler::compile_block(const Prog& main) {
  begin_block();
  s::uint32_t start = 0;
  try {
    start = compile_statements(main);
  } catch (const needs_polls&) {
    undo_block();
    return compile_block(main);
  } catch (...) {
    undo_block();
    throw;
  }
  if (mSession->undo.extent.units == 0 and
      s::ranges::none_of(main.body.stmts, is_executable)) {
    undo_block();
    return s::nullopt;
  }
  finish_block();
  return start;
}

void Compiler::pass_over() {
  Session& session = *mSession;
  session.exits.insert(session.exits.end(), session.entries.begin(),
                       session.entries.end());
}

// ------------------------------------------------------------------
// what a block changes
// ------------------------------------------------------------------

void Compiler::touch(s::uint32_t index) {
  if (mSession == nullptr or index >= mSession->undo.areas_count) return;
  Area& area = mAreas[index];
  if (area.touched) return;
  mSession->undo.areas.emplace_back(index, area);
  area.touched = true;
}

void Compiler::note_callee(s::uint32_t unit) {
  if (mSession == nullptr) return;
  if (mSession->in_main) mSession->reached.insert(unit);
  else if (mUnit.runs) mSession->callees[mUnit.index].insert(unit);
}

void Compiler::begin_block() {
  Session& session = *mSession;
  Undo& undo = session.undo;
  undo = Undo{};
  undo.extent = mChunk.extent();
  undo.stale = session.stale;
  undo.landing_labels = session.main.landing_labels.size();
  undo.assigned_gotos = session.main.assigned_gotos;
  undo.assigned = session.assigned.size();
  undo.statements = session.statements;
  undo.depth = session.depth;
  undo.areas_count = mAreas.size();
  undo.files = mFile.size();
  undo.blocks = mBlocks.size();
  undo.data_steps = mDataSteps;
  undo.records = mRecords;
  undo.data_bytes = mDataBytes;
  undo.shared_steps = mSharedSteps;
  undo.entry_room = mEntryRoom;
  undo.transfer_cell = mTransferCell;
  undo.clock = mClock;
  undo.main_clock = session.clock;
  undo.assigned_formats = session.main.assigned_formats;
  session.reached.clear();
  // a signal may run a handler that an earlier block has set
  session.goes_back = mPolls;
  // the nodes of a block that failed are gone, and others may be there
  mTypes.clear();
  mProducts.clear();
  mVectors.clear();
  mRanks.clear();
  mTripItems.clear();
}

void Compiler::finish_block() {
  for (const auto& [index, area] : mSession->undo.areas)
    mAreas[index].touched = false;
}

void Compiler::undo_block() {
  Session& session = *mSession;
  if (session.in_main) leave_main();
  Undo& undo = session.undo;
  const Chunk::Extent& extent = undo.extent;

  // the state of what was being compiled
  mUnit = UnitState{};
  mData = DataList{};
  mRuns.clear();
  mWritten.clear();
  mWrittenNames.clear();
  mPartials.clear();
  mFunctionCells.clear();
  mFunction = nullptr;
  mUnitPrefix.clear();
  mTasks.clear();
  mOperands.clear();
  mDecisions.clear();
  mElements.clear();
  mBuilds.clear();
  mTrips.clear();
  mWork.clear();
  mLoops.clear();
  mBranches.clear();
  mOpenBlocks.clear();
  mCopy = TerminalCopy{};
  mDepth = 0;
  mTemps = false;

  // units
  for (auto it = undo.procedures.rbegin(); it != undo.procedures.rend(); ++it) {
    if (it->second) mProcedures.insert_or_assign(it->first, *it->second);
    else mProcedures.erase(it->first);
  }
  for (auto& [name, procedure] : mProcedures)
    if (procedure.unit != NO_CELLS and procedure.unit >= extent.units)
      procedure.unit = NO_CELLS;
  for (s::size_t index : undo.dropped)
    mFile[index].dropped = false;
  cut_to(mFile, undo.files);
  mEntryRoom = undo.entry_room;
  for (Undo::Unit& unit : undo.units) {
    mChunk.units[unit.index] = s::move(unit.desc);
    mSources[unit.index] = s::move(unit.source);
    session.callees[unit.index] = s::move(unit.callees);
  }
  cut_to(mSources, extent.units);
  session.callees.resize(extent.units);
  session.stale = s::move(undo.stale);
  auto added = [](s::size_t size) {
    return [size](const auto& item) { return item.second >= size; };
  };
  s::erase_if(mIntrinsicUnits, added(extent.units));

  // storage
  for (auto& [index, area] : undo.areas)
    mAreas[index] = s::move(area);
  cut_to(mAreas, undo.areas_count);
  s::erase_if(mAreaNames, added(undo.areas_count));
  mTransferCell = undo.transfer_cell;
  for (const Data* list : undo.evaluated)
    session.evaluated.erase(list);
  mDataSteps = undo.data_steps;
  mRecords = undo.records;
  mDataBytes = undo.data_bytes;
  mSharedSteps = undo.shared_steps;

  undo_main();
  cut_to(mBlocks, undo.blocks);
  mClock = undo.clock;

  if (undo.format_labels) mChunk.format_labels = s::move(*undo.format_labels);
  mChunk.cut(extent);
  s::erase_if(mConstants, added(extent.constants));
  s::erase_if(mNames, added(extent.names));
}

void Compiler::undo_main() {
  Session& session = *mSession;
  const Undo& undo = session.undo;
  session.statements = undo.statements;
  session.depth = undo.depth;
  session.clock = undo.main_clock;
  cut_to(session.assigned, undo.assigned);
  UnitState& main = session.main;
  if (undo.extent.units == 0) {
    main = UnitState{};
    session.exits.clear();
    return;
  }
  for (const s::string& name : undo.cells)
    main.cells.erase(name);
  for (int label : undo.labels)
    main.labels.erase(label);
  for (int label : undo.formats)
    main.formats.erase(label);
  for (int label : undo.format_nodes)
    main.format_nodes.erase(label);
  for (StmtFunction* function : undo.functions) {
    function->index = NO_REF;
    function->params.clear();
  }
  cut_to(main.landing_labels, undo.landing_labels);
  main.assigned_gotos = undo.assigned_gotos;
  main.assigned_formats = undo.assigned_formats;
}

// ------------------------------------------------------------------
// definitions
// ------------------------------------------------------------------

void Compiler::set_procedure(
    const s::string& key,
    s::optional<Procedure> procedure)
{
  auto it = mProcedures.find(key);
  s::optional<Procedure> old;
  if (it != mProcedures.end()) old = it->second;
  mSession->undo.procedures.emplace_back(key, old);
  if (procedure) mProcedures.insert_or_assign(key, *procedure);
  else if (old) mProcedures.erase(it);
}

// Another definition takes its place, but not one in the same block.
void Compiler::drop_source(s::size_t index) {
  if (index >= mSession->undo.files)
    error("the block defines " +
          (mFile[index].name.empty() ? "BLOCK DATA"
                                     : quoted(mFile[index].name)) + " twice");
  mFile[index].dropped = true;
  mSession->undo.dropped.push_back(index);
}

// A definition takes the place of an earlier one of its name. The code that
// calls a unit stays, and calls the new one, which is compiled when a block
// reaches it.
void Compiler::add_definition(Source source) {
  mLine = source.node->line;
  s::string key = SymbolTable::key(source.name);
  s::size_t index = mFile.size();
  if (source.parameters == nullptr) {
    for (s::size_t i = 0; i < index; ++i)
      if (not mFile[i].dropped and mFile[i].parameters == nullptr and
          SymbolTable::key(mFile[i].name) == key)
        drop_source(i);
    mFile.push_back(s::move(source));
    return;
  }
  s::size_t old = SIZE_MAX;
  s::uint32_t unit = NO_CELLS;
  if (auto it = mProcedures.find(key); it != mProcedures.end()) {
    old = it->second.source;
    unit = it->second.unit;
    if (it->second.entry != 0)
      error(quoted(key) + " is an ENTRY of " + quoted(mFile[old].name));
  }
  for (const Entry* entry : source.entries) {
    auto it = mProcedures.find(SymbolTable::key(entry->name));
    if (it == mProcedures.end() or it->second.source == old) continue;
    mLine = entry->line;
    error(quoted(entry->name) + " is defined in an earlier block, not as an "
          "ENTRY of " + quoted(key));
  }
  if (unit != NO_CELLS) {
    check_interface(unit, source);
    mSession->stale.insert_or_assign(unit, index);
  }
  if (old != SIZE_MAX) {
    for (const Entry* entry : mFile[old].entries)
      set_procedure(SymbolTable::key(entry->name), s::nullopt);
    drop_source(old);
  }
  set_procedure(key, Procedure{index, 0, unit});
  for (s::size_t i = 0; i < source.entries.size(); ++i)
    set_procedure(SymbolTable::key(source.entries[i]->name),
                  Procedure{index, i + 1,
                            unit == NO_CELLS
                                ? NO_CELLS
                                : unit + static_cast<s::uint32_t>(i + 1)});
  mFile.push_back(s::move(source));
}

// Code that calls the unit knows its type, its ENTRYs, and which arguments
// are alternate returns.
void Compiler::check_interface(
    s::uint32_t unit,
    const Source& source) const
{
  const Source& old = mSources[unit];
  auto matches = [&](
      s::size_t i,
      s::string_view name,
      FunType type,
      const s::vector<s::string_view>& parameters)
  {
    const UnitDesc& desc = mChunk.units[unit + i];
    return desc.name == SymbolTable::key(name) and
           desc.result.type == type.type and desc.result.size == type.size and
           desc.result.varlen == type.varlen and
           stars(*mSources[unit + i].parameters) == stars(parameters);
  };
  bool same = old.entries.size() == source.entries.size() and
              matches(0, source.name,
                      source.function != nullptr ? source.function->return_type
                                                 : FunType(TY::VOID),
                      *source.parameters);
  for (s::size_t i = 0; same and i < source.entries.size(); ++i) {
    const Entry& entry = *source.entries[i];
    same = matches(i + 1, entry.name, entry.rtype, entry.parameters);
  }
  if (not same)
    error("the definition of " + quoted(source.name) + " that earlier blocks "
          "use has another type, other ENTRYs or other alternate returns");
}

// Places the blocks that got larger anew, and changes the code that knows
// where they were.
void Compiler::grow_areas() {
  s::vector<s::pair<Area*, s::uint32_t>> grown;
  mUnitPrefix.clear();
  for (const auto& [index, before] : mSession->undo.areas) {
    Area& area = mAreas[index];
    if (area.offset == NO_CELLS or area.size <= area.room) continue;
    grown.emplace_back(
        &area, allocate(area.name, FunType(TY::UNKNOWN), area.size));
  }
  // nothing fails from here on
  for (auto [area, place] : grown) {
    move_storage(StorageMove{area->offset, place,
                             static_cast<s::uint32_t>(area->room)});
    for (Run& run : area->runs)
      run.offset = run.offset - area->offset + place;
    area->offset = place;
    area->room = area->size;
  }
}

void Compiler::move_storage(const StorageMove& move) {
  auto change = [&move](s::uint32_t& offset) {
    if (offset - move.from < move.size) offset += move.to - move.from;
  };
  for (s::size_t at = 0; at < mChunk.code.size();
       at += mChunk.instruction_size(at))
    if (names_storage(static_cast<Op>(mChunk.code[at])))
      change(mChunk.code[at + 1]);
  for (ArrayDesc& array : mChunk.arrays)
    if (array.ref == NO_REF and array.constant == nullptr) change(array.base);
  for (auto& [name, cell] : mSession->main.cells)
    if (cell.ref == NO_REF) change(cell.offset);
  mChunk.moves.push_back(move);
  ++mChunk.revision;
}

// A dummy procedure may be a new function with an ENTRY that has a longer
// result.
void Compiler::raise_rooms() {
  if (mEntryRoom == mSession->undo.entry_room) return;
  for (s::size_t at = 0; at < mChunk.code.size();
       at += mChunk.instruction_size(at))
    if (static_cast<Op>(mChunk.code[at]) == Op::RESULT_S)
      mChunk.code[at + 1] = s::max(mChunk.code[at + 1], mEntryRoom);
}

bool Compiler::is_placed_before(s::string_view name) {
  s::uint64_t before = mSession->undo.extent.storage_size;
  if (s::optional<Member> member = area_member(name))
    return mAreas[member->area].offset < before;
  auto it = mUnit.cells.find(name);
  return it != mUnit.cells.end() and it->second.offset < before;
}

// ------------------------------------------------------------------
// the main program
// ------------------------------------------------------------------

void Compiler::enter_main() {
  mUnit = s::exchange(mSession->main, UnitState{});
  s::swap(mClock, mSession->clock);
  mUnitPrefix.clear();
  mSession->in_main = true;
}

void Compiler::leave_main() {
  mSession->main = s::exchange(mUnit, UnitState{});
  s::swap(mClock, mSession->clock);
  mOpenBlocks.clear();
  mSession->in_main = false;
}

// Compiles the statements that are new, with all they need, and appends them
// to the program. Returns where they start.
s::uint32_t Compiler::compile_statements(const Prog& main) {
  Session& session = *mSession;
  if (mChunk.units.empty()) open_main(main);
  else enter_main();
  s::uint32_t start = compile_main(main);
  leave_main();
  compile_reached();
  if (session.undo.placed) initialize_others();
  auto store = [this](s::size_t index) {
    if (mAreas[index].offset != NO_CELLS) store_area(mAreas[index]);
  };
  for (const auto& [index, before] : session.undo.areas)
    store(index);
  for (s::size_t i = session.undo.areas_count; i < mAreas.size(); ++i)
    store(i);

  // nothing fails from here on
  auto added = mChunk.labels.begin() +
               static_cast<s::ptrdiff_t>(session.undo.extent.labels);
  if (added != mChunk.labels.end()) {
    s::ranges::sort(added, mChunk.labels.end(), LabelTarget::before);
    s::ranges::inplace_merge(mChunk.labels, added, LabelTarget::before);
  }
  session.callees.front().insert(session.reached.begin(),
                                 session.reached.end());
  for (s::size_t word : session.exits)
    mChunk.code[word] = start;
  session.entries = s::exchange(session.exits, {session.undo.exit});
  return start;
}

// All that COMMON, EQUIVALENCE and the declarations say is known before the
// first executable statement: later blocks have none of them (ADR-037).
void Compiler::open_main(const Prog& main) {
  Source source = unit_source(&main);
  add_unit(source);
  enter_main();
  open_unit(source);
  mUnit.runs = true;
  mSession->body = open_block();
  read_declarations(main.body);
  bool shared = false;
  for (const ASTNode* node : main.body.stmts) {
    if (auto* param = dynamic_cast<const Param*>(node)) define_param(*param);
    shared = shared or dynamic_cast<const Common*>(node) != nullptr or
             dynamic_cast<const Equivalence*>(node) != nullptr;
  }
  if (shared) lay_out_areas();
}

// The statements after those of the last block, and a jump to the next one's:
// SUSPEND, until there is one.
s::uint32_t Compiler::compile_main(const Prog& main) {
  Session& session = *mSession;
  // what no statement of another block uses
  mUnit.used_functions.clear();
  mUnit.references.clear();
  mUnit.arg_cells.clear();
  mUnit.args = 0;
  mUnit.trip_cells.clear();
  mUnit.terminals.clear();
  mUnit.loop_cells.clear();
  mUnit.label_refs.clear();
  mUnit.assigned_labels.clear();
  mUnit.return_cell = NO_CELLS;
  mUnit.element_cells = NO_CELLS;
  mUnit.cursors = 0;
  mOpenBlocks.push_back(session.body);
  mMaxDepth = 0;
  s::uint32_t start = here();
  s::size_t first = session.statements;
  compile_body(main.body.stmts, first);
  session.statements = main.body.stmts.size();
  emit_poll();
  session.undo.exit = emit_jump(Op::JUMP);
  patch(session.undo.exit);
  emit(Op::SUSPEND);
  mOpenBlocks.pop_back();
  resolve_block(start);
  compile_functions();
  assert(mUnit.steps.empty());
  // the blocks of the main program do not wait for each other
  if (mMaxDepth > session.depth) {
    mChunk.stack_size += mMaxDepth - session.depth;
    session.depth = mMaxDepth;
  }
  assert(mDepth == 0 and mOperands.empty() and mLoops.empty());
  initialize_unit(first);
  return start;
}

// The labels and formats the block uses, which may be those of earlier
// blocks, and what its ASSIGN statements add for all assigned GO TOs and
// formats.
void Compiler::resolve_block(s::uint32_t start) {
  Session& session = *mSession;
  for (const LabelRef& ref : mUnit.label_refs) {
    auto it = mUnit.labels.find(ref.label);
    if (it == mUnit.labels.end())
      error("label " + s::to_string(ref.label) + " is not defined");
    mChunk.code[ref.word] = it->second.target;
    session.goes_back = session.goes_back or it->second.target < start;
  }
  bool assigned_goto = mUnit.assigned_gotos > session.undo.assigned_gotos;
  session.goes_back = session.goes_back or assigned_goto;

  for (int label : mUnit.assigned_labels)
    if (s::ranges::find(session.assigned, label) == session.assigned.end())
      session.assigned.push_back(label);
  // the labels from index first on
  auto each = [&](s::size_t first, auto work) {
    for (s::size_t i = first; i < session.assigned.size(); ++i)
      work(session.assigned[i]);
  };
  if (mUnit.assigned_gotos != 0)
    each(session.undo.assigned_gotos == 0 ? 0 : session.undo.assigned,
         [this](int label) {
           if (auto it = mUnit.labels.find(label); it != mUnit.labels.end())
             add_label(label, it->second.target, it->second.block);
           for (const LandingLabel& l : mUnit.landing_labels)
             if (l.label == label) add_label(label, l.target, l.block);
         });
  if (mUnit.assigned_formats)
    each(session.undo.assigned_formats ? session.undo.assigned : 0,
         [this](int label) {
           if (mUnit.format_nodes.contains(label))
             mChunk.format_labels.push_back(
                 FormatLabel{label, 0, format_index(label)});
         });
  for (int label : session.undo.formats) {
    const Format& node = *mUnit.format_nodes.at(label);
    mChunk.formats[mUnit.formats.at(label)] =
        FormatCode(node.text, node.items);
  }
}

// ------------------------------------------------------------------
// the units
// ------------------------------------------------------------------

// Compiles the units that are new, and those with a new definition that the
// block may call. Others wait for a block that does: what they call may not
// be defined yet.
void Compiler::compile_reached() {
  Session& session = *mSession;
  s::vector<s::uint32_t> open(session.reached.begin(), session.reached.end());
  if (session.goes_back)
    open.insert(open.end(), session.callees.front().begin(),
                session.callees.front().end());
  uset<s::uint32_t> seen;
  s::size_t next = s::max<s::size_t>(session.undo.extent.units, 1);
  do {
    for (; next < mSources.size(); ++next)
      if (mSources[next].node == nullptr) compile_intrinsic_unit(next);
      else if (not mSources[next].entry) compile_unit(next);
    if (session.stale.empty() or open.empty()) return;
    s::uint32_t unit = mChunk.units[open.back()].owner;
    open.pop_back();
    if (not seen.insert(unit).second) continue;
    if (auto it = session.stale.find(unit); it != session.stale.end())
      replace_unit(unit, it->second);
    const uset<s::uint32_t>& callees = session.callees[unit];
    open.insert(open.end(), callees.begin(), callees.end());
  } while (true);
}

// Compiles the definition mFile[from] in place of that of the unit index. Its
// variables are new ones; the result stays where callers find it.
void Compiler::replace_unit(s::uint32_t index, s::size_t from) {
  Session& session = *mSession;
  s::vector<FormatLabel>& formats = mChunk.format_labels;
  auto old_format = [index](const FormatLabel& f) { return f.unit == index; };
  if (s::ranges::any_of(formats, old_format)) {
    if (not session.undo.format_labels) session.undo.format_labels = formats;
    s::erase_if(formats, old_format);
  }
  s::uint32_t added = add_unit(mFile[from]);
  auto count = static_cast<s::uint32_t>(mChunk.units.size()) - added;
  for (s::uint32_t i = 0; i < count; ++i) {
    UnitDesc& desc = mChunk.units[index + i];
    UnitDesc& next = mChunk.units[added + i];
    next.owner = index;
    next.cell = desc.cell;
    session.undo.units.push_back(Undo::Unit{
        s::exchange(desc, s::move(next)),
        s::exchange(mSources[index + i], s::move(mSources[added + i])),
        s::exchange(session.callees[index + i], {}), index + i});
  }
  cut_to(mChunk.units, added);
  cut_to(mSources, added);
  session.callees.resize(added);
  session.stale.erase(index);
  ++mChunk.revision;
  compile_unit(index);
}

} // namespace f77i
