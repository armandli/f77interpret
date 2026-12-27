#include <vm.h>

#include <sys/mman.h>

#include <cassert>
#include <cstring>

#include <algorithm>
#include <new>
#include <utility>

#include <arith.h>
#include <parser_util.h>
#include <typing.h>

// The state of the units, calls, and what refs stand for (ADR-048).

namespace f77i {

namespace {

// the most bytes a ref describes, and more than any memory it can stand for
constexpr s::uint64_t MAX_EXTENT = UINT32_MAX;
constexpr s::uint64_t PAST_EXTENT = MAX_EXTENT + 1;

// calls named in the message of an error
constexpr int MAX_CALLS = 8;

} // namespace

void VM::TempText::FreeBlock::operator()(char* p) const {
  if (size == 0) delete[] p;
  else ::munmap(p, size);
}

void VM::TempText::next_block(s::size_t bytes) {
  // the size of a growing array says nothing about the texts after it
  const Block& last = blocks[top.block];
  s::size_t size = s::max({bytes, last.own ? 0 : 2 * last.size, FIRST});
  if (top.block + 1 == blocks.size() or blocks[top.block + 1].size < bytes) {
    blocks.resize(top.block + 1);
    add_block(size);
  }
  top = Mark{top.block + 1, 0};
}

char* VM::TempText::allocate_own(s::size_t bytes) {
  if (top.used + bytes <= blocks[top.block].size) return allocate(bytes);
  if (top.block + 1 == blocks.size() or blocks[top.block + 1].size < bytes) {
    blocks.resize(top.block + 1);
    if (bytes <= LARGE) {
      add_block(bytes);
    } else {
      void* p = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANON, -1, 0);
      if (p == MAP_FAILED) throw s::bad_alloc();
      blocks.push_back(Block{{static_cast<char*>(p), FreeBlock{bytes}},
                             bytes});
    }
  }
  trimmed = SIZE_MAX;
  Block& block = blocks[top.block + 1];
  block.own = true;
  // full, so that nothing else gets in it
  top = Mark{top.block + 1, block.size};
  return block.data.get();
}

void VM::TempText::free_own(const char* p) {
  for (s::size_t i = top.block + 1; i-- > 0;)
    if (blocks[i].own and blocks[i].data.get() == p) {
      blocks[i] = Block{{}, 0};
      return;
    }
}

void VM::TempText::trim() {
  if (blocks.size() > top.block + 2) blocks.resize(top.block + 2);
  if (blocks.size() == top.block + 2) {
    blocks.back().own = false;
    if (blocks.back().data.get_deleter().size != 0) blocks.pop_back();
  }
  trimmed = top.block;
}

void VM::FreeStorage::operator()(void* p) const {
  if (size == 0) s::free(p);
  else ::munmap(p, size);
}

// Storage and the tables that change while the program runs.
void VM::set_up() {
  s::size_t size = s::max<s::size_t>(mChunk.storage_size, 1);
  mStorage.reset(static_cast<unsigned char*>(s::calloc(size, 1)));
  if (mStorage == nullptr)
    fail(mChunk.code.data() + mChunk.units.front().entry,
         "cannot allocate the program's storage of " + s::to_string(size) +
         " bytes");
  extend();
}

void VM::extend() {
  s::size_t units = mUnits.size();
  s::size_t arrays = mArrays.size();
  const Unit* old_units = mUnits.data();
  const Ref* old_refs = mRefs.data();
  mStack.resize(mChunk.stack_size + 1);
  mUnits.resize(mChunk.units.size());
  mRefs.resize(mChunk.refs.size());
  mArrays.resize(mChunk.arrays.size());
  mBuffers.resize(mChunk.refs.size());
  mReturns.resize(mChunk.functions.size());
  mFormats.resize(mChunk.format_sites);
  bool changed = mLoaded.revision != mChunk.revision;
  bool moved = changed or mUnits.data() != old_units or
               mRefs.data() != old_refs or
               mLoaded.code != mChunk.code.data();
  load_units(moved ? 0 : units);
  load_arrays(changed ? 0 : arrays);
  mLoaded.revision = mChunk.revision;
  mLoaded.code = mChunk.code.data();
  mUnit = mUnits.data();
  mUnit->active = true;

  unsigned char* storage = mStorage.get();
  for (; mLoaded.moves < mChunk.moves.size(); ++mLoaded.moves) {
    const StorageMove& move = mChunk.moves[mLoaded.moves];
    s::memcpy(storage + move.to, storage + move.from, move.size);
  }
  for (; mLoaded.variables < mChunk.variables.size(); ++mLoaded.variables) {
    const Variable& v = mChunk.variables[mLoaded.variables];
    if (v.type.type == TY::CHARACTER)
      s::memset(storage + v.offset, ' ', v.size);
  }
  for (; mLoaded.initials < mChunk.initials.size(); ++mLoaded.initials)
    initialize(mChunk.initials[mLoaded.initials]);
}

void VM::load_units(s::size_t first) {
  auto storage = reinterpret_cast<s::uintptr_t>(mStorage.get());
  for (s::size_t i = first; i < mUnits.size(); ++i) {
    const UnitDesc& desc = mChunk.units[i];
    mUnits[i].entry = mChunk.code.data() + desc.entry;
    mUnits[i].params = desc.params;
    mUnits[i].owner = &mUnits[desc.owner];
    mUnits[i].refs = desc.params == 0 ? nullptr : mRefs.data() + desc.refs;
    mUnits[i].result = storage + desc.cell;
  }
}

// The bounds of all arrays are in one table; when it moves all arrays are
// loaded again. Those of a dummy are set on entry to its unit.
void VM::load_arrays(s::size_t first) {
  s::size_t dims = first == 0 ? 0 : mDims.size();
  for (s::size_t i = first; i < mArrays.size(); ++i)
    dims += mChunk.arrays[i].dims.size();
  if (dims > mDims.capacity()) {
    if (first != 0) return load_arrays(0);
    mDims.reserve(s::max(dims, 2 * mDims.capacity()));
  }
  if (first == 0) mDims.clear();
  auto storage = reinterpret_cast<s::uintptr_t>(mStorage.get());
  for (s::size_t i = first; i < mArrays.size(); ++i) {
    const ArrayDesc& desc = mChunk.arrays[i];
    bool constant = desc.constant != nullptr and desc.extent != 0;
    mArrays[i] = Array{constant ? reinterpret_cast<s::uintptr_t>(
                                      desc.constant->bytes.data())
                                : storage + desc.base, desc.extent,
                       desc.count, mDims.data() + mDims.size(),
                       static_cast<s::uint32_t>(desc.type.size),
                       static_cast<s::uint32_t>(desc.dims.size()),
                       desc.type.type == TY::CHARACTER, false};
    mDims.insert(mDims.end(), desc.dims.begin(), desc.dims.end());
  }
}

void VM::initialize(const InitialData& initial) {
  const char* data = mChunk.data.data() + initial.data;
  unsigned char* to = mStorage.get() + initial.offset;
  if (initial.size == 1 and initial.stride == 1) {
    s::memset(to, *data, initial.count);
    return;
  }
  for (s::uint32_t i = 0; i < initial.count; ++i)
    s::memcpy(to + s::size_t{i} * initial.stride, data, initial.size);
}

// ------------------------------------------------------------------
// errors
// ------------------------------------------------------------------

void VM::fail(const s::uint32_t* ip, s::string message) const {
  s::string calls;
  int count = 0;
  for (const Unit* unit = mUnit; unit != nullptr and unit->caller != nullptr;
       unit = unit->caller) {
    if (++count > MAX_CALLS) {
      calls += ", ...";
      break;
    }
    calls += (calls.empty() ? " (in " : " of ") +
             quoted(mChunk.units[unit - mUnits.data()].name) +
             ", called at " + line_at(unit->return_ip);
  }
  if (not calls.empty()) message += calls + ")";
  throw execution_error(line_at(ip) + ": " + message);
}

s::string VM::native_calls() {
  s::string calls;
  const s::uint32_t* ip = mNativeIp;
  for (const Unit* unit = mUnit; unit != nullptr; unit = unit->caller) {
    const s::string& name = mChunk.units[unit - mUnits.data()].name;
    calls += line_at(ip) + " of " +
             (name.empty() ? "the main program" : quoted(name)) + "\n";
    ip = unit->return_ip;
  }
  return calls;
}

void VM::check_data(
    const s::uint32_t* ip,
    const s::string& name,
    const Ref& ref) const
{
  if (is_missing(ref))
    fail(ip, "the dummy argument " + quoted(name) + " has no actual argument");
  if (is_lost(ref))
    fail(ip, quoted(name) + " cannot be used: its length or bounds depend on "
         "a dummy argument that has no actual argument");
  if (is_procedure(ref))
    fail(ip, "the dummy argument " + quoted(name) +
         " is a procedure, not a variable");
}

void VM::bad_ref(
    const s::uint32_t* ip,
    s::uint32_t ref,
    s::uint64_t needed) const
{
  check_data(ip, mChunk.refs[ref], mRefs[ref]);
  const UnitDesc& unit = mChunk.units[mUnit->owner - mUnits.data()];
  if (ref - unit.dummies < unit.results)
    fail(ip, "the function " + quoted(mChunk.refs[ref]) + " of length " +
         s::to_string(needed) + " is referenced as one of length " +
         s::to_string(mRefs[ref].extent));
  fail(ip, "the dummy argument " + quoted(mChunk.refs[ref]) + " of " +
       s::to_string(needed) + " bytes has an actual argument of " +
       s::to_string(mRefs[ref].extent));
}

void VM::bad_length(const s::uint32_t* ip, s::uint32_t ref) const {
  s::string name = quoted(mChunk.refs[ref]);
  if (is_lost(mRefs[ref])) check_data(ip, mChunk.refs[ref], mRefs[ref]);
  if (is_missing(mRefs[ref]))
    fail(ip, "the dummy argument " + name + " has no actual argument");
  fail(ip, "the actual argument of the dummy procedure " + name +
       " is no CHARACTER function");
}

void VM::bad_index(
    const s::uint32_t* ip,
    s::uint32_t array,
    s::size_t dim,
    s::int64_t index) const
{
  const ArrayDesc& desc = mChunk.arrays[array];
  if (desc.ref != NO_REF) check_data(ip, desc.name, mRefs[desc.ref]);
  const ArrayDim& d = mArrays[array].dims[dim];
  bool open = desc.assumed and dim + 1 == desc.dims.size();
  if (index >= d.lower and (open or index <= d.upper)) bad_element(ip, array);
  fail(ip, outside_bounds(desc, dim, d, index));
}

void VM::bad_element(const s::uint32_t* ip, s::uint32_t array) const {
  const ArrayDesc& desc = mChunk.arrays[array];
  const Ref& ref = mRefs[desc.ref];
  check_data(ip, desc.name, ref);
  fail(ip, "an element of the array " + quoted(desc.name) +
       " is outside its actual argument of " + s::to_string(ref.extent) +
       " bytes");
}

// ------------------------------------------------------------------
// calls
// ------------------------------------------------------------------

// Starts unit with count Refs at args; ip is where the caller goes on. More
// arguments than dummies are ignored, a missing one is an error once used
// (gfortran -std=legacy accepts both).
const s::uint32_t* VM::call(
    Unit& unit,
    const Slot* args,
    s::size_t count,
    const s::uint32_t* ip)
{
  if (unit.owner->active)
    fail(ip, "recursive call of " +
         quoted(mChunk.units[&unit - mUnits.data()].name));
  s::size_t given = s::min<s::size_t>(count, unit.params);
  if (given != 0) s::memcpy(unit.refs, args, given * sizeof(Ref));
  for (s::size_t i = given; i < unit.params; ++i)
    unit.refs[i] = no_ref(mMissing);
  unit.owner->active = true;
  unit.return_ip = ip;
  unit.caller = mUnit;
  unit.temps = mTemps.top;
  mUnit = &unit;
  return unit.entry;
}

void VM::clear(const UnitDesc& unit) {
  s::fill_n(mRefs.begin() + unit.dummies, unit.dummy_count, no_ref(mMissing));
  for (s::uint32_t i = unit.arrays; i < unit.arrays + unit.array_count; ++i) {
    if (mChunk.arrays[i].ref == NO_REF) continue;
    Array& array = mArrays[i];
    array.address = reinterpret_cast<s::uintptr_t>(&mMissing);
    array.extent = 0;
    array.count = 1;
    if (array.text) array.size = 1;
    for (s::uint32_t dim = 0; dim < array.rank; ++dim)
      array.dims[dim].extent = 0;
  }
}

// The procedure of a CALL_REF with its operands at ip. A CALL of a function
// ignores the result, but the one of a CHARACTER function needs a place.
VM::Unit& VM::dummy_procedure(const s::uint32_t* ip) {
  const Ref& ref = mRefs[ip[0]];
  if (not is_procedure(ref)) bad_procedure(ip);
  auto index = (ref.address - reinterpret_cast<s::uintptr_t>(mUnits.data())) /
               sizeof(Unit);
  FunType result = mChunk.units[index].result;
  auto wanted = static_cast<TY>(ip[2]);
  bool text = result.type == TY::CHARACTER;
  if (wanted == TY::VOID ? text
                         : wanted != result.type or
                           (not text and ip[3] != result.size))
    bad_procedure(ip);
  return mUnits[index];
}

void VM::bad_procedure(const s::uint32_t* ip) const {
  const Ref& ref = mRefs[ip[0]];
  s::string name = "the dummy procedure " + quoted(mChunk.refs[ip[0]]);
  if (is_missing(ref)) fail(ip, name + " has no actual argument");
  if (not is_procedure(ref))
    fail(ip, "the actual argument of " + name + " is not a procedure");
  auto index = (ref.address - reinterpret_cast<s::uintptr_t>(mUnits.data())) /
               sizeof(Unit);
  const UnitDesc& unit = mChunk.units[index];
  FunType wanted(static_cast<TY>(ip[2]), s::size_t{ip[3]});
  fail(ip, name + " is " + quoted(unit.name) + ", " +
       (unit.result.type == TY::VOID
            ? s::string("a subroutine")
            : "a function of type " + s::string(type_text(unit.result))) +
       ", but is " + (wanted.type == TY::VOID
            ? s::string("called as a subroutine")
            : "referenced as one of type " + type_text(wanted)));
}

// ------------------------------------------------------------------
// handlers of signals (ADR-062)
// ------------------------------------------------------------------

// A handler is called like any other unit, but while a statement may wait for
// input: its values are on a stack of their own. One that is active waits
// until it has returned; until then the system would hold back its signal.
bool VM::run_handlers() {
  if (not mRunning) return false;
  auto unit_of = [this](s::int64_t handler) -> Unit& {
    return mUnits[static_cast<s::size_t>(handler - SignalQueue::FIRST_UNIT)];
  };
  bool ran = false;
  while (auto caught = mSystem.signals.take([&](s::int64_t handler) {
    return not unit_of(handler).owner->active;
  })) {
    ran = true;
    s::int32_t number = caught->number;
    Slot argument[2];
    Ref ref{reinterpret_cast<s::uintptr_t>(&number), sizeof number,
            sizeof number};
    s::memcpy(argument, &ref, sizeof ref);
    s::vector<Slot> stack(mChunk.stack_size + 1);
    // what the statement or loop that waits has of the VM
    IoControl control = s::exchange(mControl, IoControl{});
    UnitSpecs specs = s::exchange(mSpecs, UnitSpecs{});
    Rows rows = mRows;
    s::vector<Layout> layouts = s::move(mLayouts);
    TempText::Mark temps = mElementTemps;
    Slot landed = mLanded;
    Unit* returned = mReturned;
    const s::uint32_t* native = mNativeIp;
    const s::uint32_t* poll = mPollIp;
    const Unit* unit = mUnit;
    call(unit_of(caught->handler), argument, 1, mPollIp);
    int status = execute(stack.data());
    if (mUnit != unit) throw ProgramEnd{status};
    mControl = s::move(control);
    mSpecs = s::move(specs);
    mRows = rows;
    mLayouts = s::move(layouts);
    mElementTemps = temps;
    mLanded = landed;
    mReturned = returned;
    mNativeIp = native;
    mPollIp = poll;
  }
  return ran;
}

// The number that SIGNAL takes for the procedure whose Ref is at at.
s::int64_t VM::handler_unit(const s::uint32_t* ip, const Slot* at) {
  Ref ref;
  s::memcpy(&ref, at, sizeof ref);
  if (not is_procedure(ref))
    fail(ip, "the handler of a signal is not a procedure");
  auto index = (ref.address - reinterpret_cast<s::uintptr_t>(mUnits.data())) /
               sizeof(Unit);
  if (mChunk.units[index].result.type == TY::CHARACTER)
    fail(ip, "the handler of a signal must not be the CHARACTER function " +
         quoted(mChunk.units[index].name));
  s::int64_t handler = static_cast<s::int64_t>(index) +
                       SignalQueue::FIRST_UNIT;
  mSystem.signals.admit(handler);
  return handler;
}

// ------------------------------------------------------------------
// refs
// ------------------------------------------------------------------

void VM::set_length(
    const s::uint32_t* ip,
    s::uint32_t ref,
    s::int64_t length)
{
  if (length >= s::int64_t{NO_LENGTH})
    fail(ip, "the length " + s::to_string(length) + " of " +
         quoted(mChunk.refs[ref]) + " is too large");
  mRefs[ref].length = static_cast<s::uint32_t>(s::max<s::int64_t>(length, 0));
}

Slot VM::automatic(
    const s::uint32_t* ip,
    s::uint32_t ref,
    s::uint64_t bytes,
    bool text)
{
  Buffer& buffer = mBuffers[ref];
  if (buffer.data == nullptr or buffer.size < bytes) {
    s::size_t size = s::max<s::size_t>(bytes, 1);
    buffer.data.reset(static_cast<unsigned char*>(s::calloc(size, 1)));
    buffer.size = size;
    if (buffer.data == nullptr)
      fail(ip, "no memory for " + quoted(mChunk.refs[ref]) + " of " +
           s::to_string(bytes) + " bytes");
    if (text) s::memset(buffer.data.get(), ' ', size);
  }
  return reinterpret_cast<s::uintptr_t>(buffer.data.get());
}

// Computes strides and the extents that are within the ref's memory; bounds
// holds those of the dimensions with bounds that are not constant. Strides
// stop at PAST_EXTENT, so no offset of a valid subscript wraps around.
void VM::bind(
    const s::uint32_t* ip,
    s::uint32_t index,
    const Slot* bounds)
{
  const ArrayDesc& desc = mChunk.arrays[index];
  Array& array = mArrays[index];
  Ref& ref = mRefs[desc.ref];
  if (array.text) array.size = ref.length;
  s::uint64_t stride = array.size;
  array.count = 1;
  for (s::uint32_t i = 0; i < array.rank; ++i) {
    ArrayDim& d = array.dims[i];
    bool open = desc.assumed and i + 1 == array.rank;
    if ((desc.adjustable >> i & 1) != 0) {
      d.lower = static_cast<s::int64_t>(*bounds++);
      d.upper = static_cast<s::int64_t>(*bounds++);
    }
    // the whole range of an INTEGER*8 is 2**64 wide
    d.extent = d.upper < d.lower ? 0
        : s::max<s::uint64_t>(static_cast<s::uint64_t>(d.upper) -
                                  static_cast<s::uint64_t>(d.lower) + 1, 1);
    d.stride = stride;
    if (__builtin_mul_overflow(array.count, d.extent, &array.count))
      array.count = UINT64_MAX;
    if (__builtin_mul_overflow(stride, d.extent, &stride) or
        stride > PAST_EXTENT)
      stride = PAST_EXTENT;
    if (open) d.extent = UINT64_MAX;
  }
  if (desc.automatic) {
    if (stride > MAX_EXTENT)
      fail(ip, "the automatic array " + quoted(desc.name) + " is larger than " +
           s::to_string(MAX_EXTENT) + " bytes");
    ref.address = automatic(ip, desc.ref, stride, array.text);
    ref.extent = static_cast<s::uint32_t>(stride);
    if (not array.text) ref.length = ref.extent;
  }
  array.address = ref.address;
  array.extent = ref.extent;
  for (s::uint32_t i = 0; i < array.rank; ++i) {
    ArrayDim& d = array.dims[i];
    if (d.stride == 0 or (d.extent <= MAX_EXTENT and
                          d.extent * d.stride <= array.extent))
      continue;
    // an element may begin in a part of the last stride; that of a vector is
    // the element
    s::uint64_t part = array.rank == 1 ? 0 : d.stride - 1;
    d.extent = s::min(d.extent, (array.extent + part) / d.stride);
  }
}

// ip is at BOUND's second operand.
s::int64_t VM::array_bound(
    const s::uint32_t* ip,
    s::uint32_t index,
    s::uint32_t what,
    s::int64_t dim) const
{
  const ArrayDesc& desc = mChunk.arrays[index];
  const Array& array = mArrays[index];
  // CLEAR took the bounds of one that is not in the list of the ENTRY
  if (desc.ref != NO_REF and not desc.temporary and not desc.section and
      mChunk.units[mUnit->owner - mUnits.data()].dummy_count != 0)
    check_data(ip, desc.name, mRefs[desc.ref]);
  if (dim == 0 and what == BOUND_SIZE)
    return static_cast<s::int64_t>(array.count);
  if (what == BOUND_CONTIGUOUS) return is_contiguous(array) ? 1 : 0;
  if (dim < 1 or dim > array.rank)
    fail(ip, array_title(desc) + " has no dimension " + s::to_string(dim));
  if (what == BOUND_ONE) return 1;
  const ArrayDim& d = array.dims[dim - 1];
  if (desc.open and dim == array.rank and what != BOUND_LOWER)
    fail(ip, "the last dimension of the assumed-size array " +
         quoted(desc.name) + " has no upper bound");
  // an empty dimension has bounds 1 and 0
  if (d.upper < d.lower) return what == BOUND_LOWER ? 1 : 0;
  if (what == BOUND_LOWER) return d.lower;
  return what == BOUND_UPPER ? d.upper
                            : wrap_add(wrap_sub(d.upper, d.lower), 1);
}

Ref VM::substring_ref(
    const s::uint32_t* ip,
    Ref ref,
    s::int64_t first,
    s::int64_t last) const
{
  const s::string& name = mChunk.names[ip[-1]];
  check_data(ip, name, ref);
  if (first > last) return Ref{ref.address, 0, 0};
  if (first < 1 or last > s::int64_t{ref.length} or
      last > s::int64_t{ref.extent})
    fail(ip, "the substring (" + s::to_string(first) + ":" +
         s::to_string(last) + ") of " + quoted(name) + " is outside its " +
         s::to_string(s::min(ref.length, ref.extent)) + " characters");
  auto skipped = static_cast<s::uint32_t>(first - 1);
  return Ref{ref.address + skipped, ref.extent - skipped,
             static_cast<s::uint32_t>(last - first + 1)};
}

// A copy of text for the time of the statement.
Ref VM::copy_ref(const s::uint32_t* ip, s::string_view text) {
  if (text.size() >= NO_LENGTH)
    fail(ip, "a character value of " + s::to_string(text.size()) +
         " characters is too long for an argument");
  char* to = temp_text(ip, text.size());
  s::memcpy(to, text.data(), text.size());
  auto size = static_cast<s::uint32_t>(text.size());
  return Ref{reinterpret_cast<s::uintptr_t>(to), size, size};
}

char* VM::temp_text(const s::uint32_t* ip, s::size_t size) {
  try {
    return mTemps.allocate(size);
  } catch (const s::bad_alloc&) {
    fail(ip, "no memory for a character value of " + s::to_string(size) +
         " characters");
  }
}

} // namespace f77i
