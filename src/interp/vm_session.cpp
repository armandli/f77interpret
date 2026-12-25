#include <vm.h>

#include <sys/mman.h>

#include <utility>

// The blocks of an interactive session (ADR-057).

namespace f77i {

namespace {

// Address space for static storage, and the least that is tried. Offsets
// reach no further than the first.
constexpr s::size_t MAX_RESERVED = UINT32_MAX;
constexpr s::size_t MIN_RESERVED = 1 << 24;

} // namespace

s::uint64_t VM::reserve_storage() {
  for (s::size_t size = MAX_RESERVED; size >= MIN_RESERVED; size /= 2) {
    void* storage = ::mmap(nullptr, size, PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    if (storage == MAP_FAILED) continue;
    mStorage = {static_cast<unsigned char*>(storage), FreeStorage{size}};
    // what is raised before the first block is not the program's
    s::feclearexcept(FE_ALL_EXCEPT);
    s::fegetexceptflag(&mExceptions, FE_ALL_EXCEPT);
    return size;
  }
  throw execution_error("cannot reserve storage for the session");
}

s::optional<int> VM::run_block(s::uint32_t start) {
  extend();
  mUnit->entry = mChunk.code.data() + start;
  s::fesetexceptflag(&mExceptions, FE_ALL_EXCEPT);
  s::optional<int> status;
  try {
    status = mTrace ? execute<true>() : execute<false>();
  } catch (...) {
    s::fegetexceptflag(&mExceptions, FE_ALL_EXCEPT);
    recover();
    mFiles.flush(6);
    throw;
  }
  s::fegetexceptflag(&mExceptions, FE_ALL_EXCEPT);
  if (status != SUSPENDED) return status;
  mFiles.flush(6);
  return s::nullopt;
}

void VM::finish() {
  const IoStatus& files = mFiles.finish();
  if (files.failed()) throw execution_error(files.message);
}

void VM::recover() {
  for (; mUnit->caller != nullptr; mUnit = mUnit->caller)
    mUnit->owner->active = false;
  mTemps.release(TempText::Mark{});
  while (mOpen > 0)
    cancel_statement(*mStatements[--mOpen]);
  mStatement = nullptr;
  // a statement may fail when it has some of its specifiers
  mControl = IoControl{};
  mSpecs = UnitSpecs{};
}

// The statement did not end: a record it was writing is gone, and one it was
// reading is passed.
void VM::cancel_statement(IoStatement& statement) {
  IoUnit* unit = statement.unit;
  if (unit == nullptr or not unit->is_busy()) return;
  if (statement.editor == statement.output) return unit->cancel_write();
  InputEditor& editor = *statement.reads;
  // but it waits for none that it has not looked at
  RecordReader* reader = unit->reader();
  if (not editor.failed() and (reader == nullptr or reader->is_open()))
    editor.finish();
  unit->end_read(editor.error());
}

} // namespace f77i
