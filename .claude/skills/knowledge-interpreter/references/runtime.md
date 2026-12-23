# Runtime: Values, Objects, Strings, Hash Tables, GC, Optimization

Paraphrased from Crafting Interpreters ch. 18–20, 26, 30.

## Contents
- Value representation
- Heap objects
- Strings
- Hash tables
- Garbage collection
- Optimization methodology
- NaN boxing

## Value Representation

- Tagged union: `Value { Type type; union { bool b; double n; Obj* obj; } as; }` —
  16 bytes on 64-bit (tag + padding + payload). Passed and stored by value.
- Constructors / checks / accessors: `NUMBER_VAL(x)`, `IS_NUMBER(v)`, `AS_NUMBER(v)`;
  never call an `AS_` accessor without the matching `IS_` check. Nil has no payload.
- Equality: compare tags, then payload per type. Never `memcmp` the struct (padding and
  unused union bytes are indeterminate).
- Type checks happen in each operator; failure ⟹ runtime error + abort.
- Fixed-size data (number, bool, nil) inline; variable-size data via `OBJ` pointer.
- Type-check helpers as inline functions, not macros (a macro evaluates a side-effecting
  argument twice).

## Heap Objects

- Every object starts with a header `Obj { ObjType type; bool is_marked; Obj* next; }`;
  concrete structs embed it as first member so `Obj*` ↔ `ObjString*` casts are valid.
  [C++] Standard-layout structs or a base class with a type tag; check tag before
  downcast.
- All allocations go through `reallocate`; every object is linked into `vm.objects`
  (intrusive list) so shutdown or sweep can reach it. Free per type (owned buffers first,
  then the object).
- Instances free only their own table array; referenced values belong to the GC.

## Strings

- `ObjString { Obj obj; int length; uint32_t hash; char* chars; }`; chars NUL-terminated
  for host interop. Literals are copied out of the source so every string owns its chars.
- Two constructors: `copy_string` (copies) and `take_string` (adopts a heap buffer, e.g.
  concatenation result). Flexible array member puts header + chars in one allocation.
- Hash computed once at creation (strings immutable ⟹ cache never stale).
- **Interning**: VM-wide set of strings; constructors look up first; equal content ⟹
  same pointer; equality and table lookups become pointer compares. `take_string` frees
  the incoming buffer on a hit.
- `+` on two strings concatenates; numbers add; anything else ⟹ runtime error (or
  define coercion explicitly).
- Encoding decisions: see String Encoding note in language-design.md.

## Hash Tables

- Load factor = entries / buckets; collisions unavoidable (pigeonhole).
- **Separate chaining** (bucket = list) vs **open addressing** (entries in the array,
  probe on collision). Open addressing + linear probing chosen for cache locality.
- FNV-1a 32-bit: `h = 2166136261; for byte: h ^= byte; h *= 16777619`.
- `Table {count, capacity, Entry* entries}`, `Entry {ObjString* key; Value value}`.
- Find:
  ```
  i = key.hash & (capacity - 1); tombstone = null
  loop:
    e = &entries[i]
    if e.key == null:
      if e is empty: return tombstone ?: e   // true empty ends the probe
      tombstone = tombstone ?: e             // remember first tombstone
    else if e.key == key: return e           // interned ⟹ pointer compare
    i = (i + 1) & (capacity - 1)
  ```
- Grow when `count + 1 > capacity * 0.75`; allocate a new array and reinsert live entries
  (index depends on capacity, so `realloc` is wrong); rehash drops tombstones; recompute
  `count`.
- Max load < 1 guarantees an empty bucket ⟹ probe terminates.
- Insert counts only brand-new keys (not reused tombstones); delete writes a tombstone
  (key null, value true) — clearing the bucket would break probe chains; tombstones
  count toward load.
- `get` on an empty table returns early (no array allocated).
- Interning lookup compares hash, length, then bytes (it cannot use pointer equality).
- Non-string keys need per-type hashing and equality.

## Garbage Collection

- **Reachability**: roots = VM value stack, call-frame closures, open upvalues, globals
  table, compiler's in-progress functions, VM-cached strings (e.g. `"init"`). Live =
  reachable from roots. Closed upvalues are reached through closures.
- **Mark-sweep**: mark from roots, trace, sweep the object list freeing unmarked and
  clearing marks on survivors.
- **Tricolor**: white (unvisited), gray (found, not traced — worklist), black (traced).
  Invariant: no black → white edges.
  ```
  mark(o): if !o or o.is_marked: return; o.is_marked = true; gray.push(o)
  trace(): while gray not empty: blacken(gray.pop())
  collect(): mark_roots(); trace(); table_remove_white(&strings); sweep();
             next_gc = bytes_allocated * GROW_FACTOR
  ```
- Gray stack grows with the system allocator, not `reallocate` (no GC re-entry). The
  mark check makes cycles terminate.
- Blacken per type: string/native → nothing; upvalue → closed value; function → name,
  constants; closure → function, upvalues; class → name, methods; instance → class,
  fields; bound method → receiver, method.
- **Weak table**: the intern set is not a root; after tracing, delete entries whose keys
  are unmarked, then sweep.
- **Trigger**: collect when `bytes_allocated > next_gc`; after collection
  `next_gc = live × 2` (initial threshold ~1 MB; tune). Trigger only on growth.
- **Stress mode**: compile flag that collects on every allocation; essential for
  finding missing roots.
- **Unrooted-temporary bugs**: any allocation may collect. Keep new or in-flight objects
  reachable: push them on the VM stack around the allocating call (adding a constant,
  interning, concatenation — `peek` operands and pop after the result exists, defining
  natives). Null-initialize a root field before the allocation that fills it.
- Latency vs throughput: stop-the-world is simplest; incremental collectors interleave
  slices with the mutator; concurrent ones run on another thread and need barriers.
  Generational: nursery collected often (copying), survivors promoted.
- Alternatives: refcounting (+ cycle collection), Cheney copying, mark-compact. Mark bit
  reset can be avoided by flipping the bit's meaning each cycle.

## Optimization Methodology

- Benchmarks encode priorities; keep a suite and check for regressions.
- **Profile first**: hotspots are rarely where intuition says.
- Benchmark shape: count work batches completed in fixed time (bigger = faster); print a
  result so work cannot be optimized away.
- Case study: `hash % capacity` consumed ~70% of runtime in table lookups; with
  power-of-two capacity, `hash & (capacity - 1)` ⟹ ~2× overall. Apply to every
  power-of-two table, including the intern set.
- Superinstructions (`OP_INVOKE`) for hot instruction sequences, with guards.
- Representation changes (NaN boxing) give diffuse gains (~10%) that profilers do not
  pinpoint; do them after targeted wins. Keep the simple representation behind a compile
  flag.
- Further: small-string optimization, inline caches, IR + optimization passes; textbooks:
  Cooper & Torczon, Appel.

## NaN Boxing

- `Value` = `uint64_t`. Doubles stored as their bits; other types live in quiet-NaN
  payload space (IEEE quiet NaN with unused mantissa bits).
  ```
  QNAN     = 0x7ffc000000000000
  SIGN_BIT = 0x8000000000000000
  IS_NUMBER(v) = (v & QNAN) != QNAN
  NIL_VAL = QNAN | 1; FALSE_VAL = QNAN | 2; TRUE_VAL = QNAN | 3
  IS_BOOL(v)   = (v | 1) == TRUE_VAL
  OBJ_VAL(p)   = SIGN_BIT | QNAN | (uint64_t)(uintptr_t)p
  IS_OBJ(v)    = (v & (QNAN | SIGN_BIT)) == (QNAN | SIGN_BIT)
  AS_OBJ(v)    = (Obj*)(uintptr_t)(v & ~(SIGN_BIT | QNAN))
  ```
- Relies on ≤ 48-bit user-space pointers. Convert double ↔ bits with `memcpy`
  ([C++] `std::bit_cast`), never pointer punning (strict aliasing).
- Equality: numbers compared as doubles to keep NaN ≠ NaN; plain bit compare is a
  compatibility trade-off.
- Halves `Value` size (16 → 8 bytes) ⟹ better cache use in stacks, arrays, tables.
