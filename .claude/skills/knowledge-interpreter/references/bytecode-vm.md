# Bytecode Compiler and Stack VM

Paraphrased from Crafting Interpreters ch. 14–17, 21–25, 27–29.

## Contents
- Why bytecode
- Chunks, constants, line info, dynamic arrays
- VM core and dispatch
- Single-pass compiler and emission
- Globals
- Locals
- Jumps and control flow
- Calls, frames, natives
- Closures and upvalues
- Classes, methods, invoke, super

## Why Bytecode

- AST cost: one heap node per syntax element, headers, child pointers ⟹ poor spatial
  locality, pointer chasing, virtual dispatch per node; GC moving objects worsens
  locality. Micro-tuning cannot fix this.
- Native code is fastest but needs a per-ISA backend, register allocation, scheduling
  (LLVM shares backends). Bytecode = dense linear instruction stream for an idealized
  ISA: emulation overhead traded for portability (p-code precedent).

## Chunks, Constants, Line Info, Dynamic Arrays

- `Chunk { code: byte[], constants: Value[], lines: int[] }`.
- Opcode = 1-byte enum; operands are raw bytes after it; each opcode has a fixed
  instruction format (operand count/width).
- Constant pool per chunk; `OP_CONSTANT idx` (1-byte idx ⟹ 256 constants; add
  `OP_CONSTANT_LONG` with 24-bit index if needed). Immediates rejected for alignment,
  endianness, and large values (strings).
- Dedicated opcodes for frequent constants (`NIL`, `TRUE`, `FALSE`) beat pool loads.
- Line info in a parallel array, not interleaved (keeps hot `code` dense); run-length
  encode to save memory.
- Dynamic array = {ptr, count, capacity}; grow `cap < 8 ? 8 : cap * 2` ⟹ amortized O(1).
- One `reallocate(ptr, old, new)` for allocate/grow/shrink/free; abort on failure; the
  hook for GC byte accounting.

## VM Core and Dispatch

- VM state: chunk/frames, `ip` (pointer to next byte), `Value stack[MAX]`, `stack_top`
  (one past top).
- Avoid a global singleton VM if embedding: pass a VM pointer so hosts can own several.
- Dispatch loop:
  ```
  for (;;) {
    #ifdef TRACE: print stack; disassemble(ip)
    switch (op = *ip++) {
      case OP_CONSTANT: push(constants[*ip++]); break;
      case OP_ADD:      { b = pop(); a = pop(); push(a + b); } break;
      case OP_RETURN:   return OK;
    }
  }
  ```
- Faster dispatch: direct threading, jump tables, computed goto — need non-standard
  C/C++ (GCC/Clang `&&label`); keep `switch` as portable fallback.
- Stack machine rationale: temporaries are LIFO; compiler emits postfix order; trivial to
  compile to. Left operand evaluated first ⟹ first pop yields the right operand.
- Binary-op macro/template: check both operand types, pop, compute, push wrapped result.
- `peek(distance)` reads without popping: operands stay rooted for the GC during checks.
- Runtime error line: `lines[ip - code - 1]` (ip already advanced past the instruction).
- Register VMs (Lua ≥ 5.0): `add a b c`, fewer instructions, harder compiler.

## Single-Pass Compiler and Emission

- Parse and emit together; no AST. Works when the language needs little surrounding
  context.
- Parser state: `{current, previous, had_error, panic_mode}`; `advance()` reports and
  skips `ERROR` tokens.
- `consume(type, msg)`; `error_at` prints `[line N] Error at 'x': msg`, sets flags,
  suppresses output while panicking.
- `emit_byte(b)` writes to the current function's chunk with `previous.line`;
  `emit_bytes(op, operand)`.
- `make_constant` errors on pool overflow ("Too many constants in one chunk.").
- `compile()` returns `!had_error`; caller discards the chunk on failure.
- Expressions via Pratt parsing (see front-end.md); operand code first, operator last.
- **Stack effect discipline**: each expression nets +1, each statement nets 0
  (expression statement ⟹ `OP_POP`). Verify by reasoning per statement form.

## Globals

- Late bound by name: `OP_DEFINE_GLOBAL idx`, `OP_GET_GLOBAL idx`, `OP_SET_GLOBAL idx`;
  `idx` = constant-pool index of the interned name string.
- Define: store `peek(0)` in the globals table, *then* pop (value stays rooted if the
  table resizes and allocates).
- Redefinition overwrites (REPL-friendly). Get of unknown ⟹ "Undefined variable".
- Set never creates: `table_set` reports a new key ⟹ delete it and raise error. Set does
  not pop (assignment is an expression).
- Avoid duplicate name constants; faster alternatives: resolve globals to slot indexes.

## Locals

- Locals live on the VM value stack; the compiler simulates the stack so each local's
  slot is fixed at compile time (lexical scope + LIFO).
- Compiler: `Local locals[256]; int local_count; int scope_depth;`,
  `Local {Token name; int depth; bool is_captured;}`.
- Depth 0 = global; `begin_scope()` increments; `end_scope()` decrements and pops
  every local deeper than the new depth (one `POP` each, or `POPN`; `CLOSE_UPVALUE`
  for captured ones).
- Declaration state machine: `add_local` sets `depth = -1` (declared, uninitialized);
  after the initializer, `mark_initialized` sets `depth = scope_depth`. Resolving a
  local with depth −1 ⟹ "Can't read local variable in its own initializer."
- Redeclaration in the same scope: scan back until a shallower depth ⟹ error; shadowing
  in an inner scope allowed.
- `resolve_local` scans from the end (innermost wins), returns slot or −1 (global).
- Declaring a local emits nothing: the initializer's value already sits in the slot.
- `OP_GET_LOCAL slot` pushes a copy; `OP_SET_LOCAL slot` stores `peek(0)`, no pop.
- Names erased from bytecode ⟹ debuggers need side metadata.
- Principle: push work into the compiler so runtime does only indexed loads/stores.

## Jumps and Control Flow

- Flat bytecode loses structure; the compiler must emit well-nested code.
- **Backpatching**:
  ```
  emit_jump(op): emit(op); emit(0xff); emit(0xff); return count - 2
  patch_jump(at): d = count - at - 2; check d <= 0xffff;
                  code[at] = d >> 8; code[at + 1] = d & 0xff
  emit_loop(start): emit(OP_LOOP); d = count - start + 2; emit(d >> 8); emit(d & 0xff)
  ```
  Offsets are relative to the byte after the operand.
- `JUMP_IF_FALSE` does not pop; every path emits its own `POP` exactly once.
- if/else: `cond; JIF then; POP; then; JUMP end; then: POP; else; end:`.
- and: `left; JIF end; POP; right; end:` (left stays as result on short-circuit).
- or: `left; JIF else; JUMP end; else: POP; right; end:` (dedicated `JUMP_IF_TRUE` is
  faster).
- while: `start: cond; JIF exit; POP; body; LOOP start; exit: POP`.
- for: scope around init; `start: cond; JIF exit; POP; JUMP body; incr_start: incr; POP;
  LOOP start; body: body; LOOP incr_start; exit: POP; end_scope`.
- `continue` jumps to the increment and must pop locals declared inside the loop body;
  `switch` without fallthrough: each case jumps to end.

## Calls, Frames, Natives

- `Function {arity, chunk, name}` per function; top-level script is an implicit nameless
  function. Each function owns its chunk.
- Compiler per function linked by `enclosing`, living on the host stack; `end_compiler()`
  returns the function and restores the enclosing compiler. Cap nesting depth.
- Function declaration: mark name initialized before compiling the body (recursion);
  parameters are locals of the outermost body scope; arity ≤ 255.
- `CallFrame { closure, ip, Value* slots }`; `frames[FRAMES_MAX]`; value stack size =
  `FRAMES_MAX * 256`. Slot 0 = callee (or receiver for methods).
- Caller's `ip` is saved in its own frame ⟹ no separate return-address stack.
- Cache `frame` pointer (and `ip`) in locals inside `run()` so the host compiler keeps
  them in registers.
- `OP_CALL argc`: callee at `peek(argc)`; `call_value` dispatches on object type;
  non-callable ⟹ runtime error. `call()`: arity check, frame overflow ⟹ "Stack
  overflow.", push frame `{closure, code start, stack_top - argc - 1}`.
- `OP_RETURN`: pop result, close upvalues ≥ `frame.slots`, pop frame, reset `stack_top`
  to `frame.slots`, push result. Implicit `NIL; RETURN` at function end. Returns are flat
  jumps in the loop, not host recursion. Top-level `return` is a compile error.
- Stack trace: walk frames innermost outward, line from `ip - code - 1`.
- Natives: separate object type holding a host function pointer; no frame; replace callee
  + args with result. Keep name and object on the stack while registering (GC safety).
  Natives need arity checks and a way to report runtime errors.

## Closures and Upvalues

- Uncaptured locals stay on the stack (fast); only captured ones move to the heap.
- Compile-time: function → constant `Function` prototype. Runtime: `OP_CLOSURE idx`
  wraps it in `Closure {function, upvalues[]}`; every function is wrapped.
- `Upvalue {Value* location; Value closed; Upvalue* next}`: a reference to a variable,
  not a copy ⟹ all sharing closures see assignments.
- Resolution:
  ```
  resolve_upvalue(c, name):
    if !c.enclosing: return -1
    if (l = resolve_local(c.enclosing, name)) != -1:
      c.enclosing.locals[l].is_captured = true; return add_upvalue(c, l, true)
    if (u = resolve_upvalue(c.enclosing, name)) != -1: return add_upvalue(c, u, false)
    return -1
  ```
  `add_upvalue` dedupes on (index, is_local). Intermediate functions relay captures they
  never use (flattening).
- `OP_CLOSURE` operands: per upvalue `is_local, index`; runtime: `is_local ?
  capture_upvalue(frame.slots + index) : frame.closure.upvalues[index]`.
- **Open** upvalue: `location` points into the stack. **Closing**: copy value into
  `closed`, repoint `location = &closed`; get/set code unchanged.
- Open-upvalue list sorted by stack address (highest first); `capture_upvalue` reuses an
  existing entry so sibling closures share one variable.
- `end_scope` emits `CLOSE_UPVALUE` for captured locals instead of `POP`;
  `close_upvalues(last)` closes all open upvalues at or above `last`.
- Loop-variable semantics: decide whether each iteration gets a fresh binding.
- Optimization (challenge): wrap only functions that capture something; measure.

## Classes, Methods, Invoke, Super

- `Class {name, methods table}`, `Instance {klass, fields table}`; instance owns its
  table array, GC owns the values.
- Declaration: `OP_CLASS name` → define variable → body: `OP_METHOD name` per method
  (closure on top, class below) → `POP`. Defined before body so methods reference it.
- `OP_GET_PROPERTY name`: check instance; field first; else bind method into
  `BoundMethod {receiver, closure}`; else runtime error. `OP_SET_PROPERTY name`: pop
  value + instance, push value. `dot()` handles `=` only if `can_assign`.
- `this` = local slot 0 (methods name slot 0 `this`; plain functions leave it unnamed).
  Calling a bound method writes receiver into `stack_top[-argc - 1]`. Nested functions
  inside methods reach `this` as an upvalue. `ClassCompiler` stack rejects `this` outside
  classes and supports nested classes.
- Initializers: calling a class allocates the instance into slot 0, then calls `init`
  with args in place; no `init` + args ⟹ arity error. Compiler emits "return slot 0" for
  `init` end and bare `return;`; value return from `init` is a compile error. Cache the
  interned `"init"` string on the VM as a GC root (null it before allocating).
- **Superinstruction `OP_INVOKE name argc`**: fuse `.name(` get + call ⟹ no bound
  method allocation; still check fields first (a field may hold a callable). ≈7.6× on
  the method-call microbenchmark. Pattern: fuse a hot sequence, keep a guard with a slow
  fallback.
- **Inheritance by copy-down**: `OP_INHERIT` copies the superclass method table into the
  subclass before its own `OP_METHOD`s; overrides overwrite. Lookup is one probe at any
  depth. Valid only while classes are closed after declaration (no monkey-patching).
- `super`: hidden local `super` in a scope around a subclass body; methods capture it as
  an upvalue. `OP_GET_SUPER name` pops superclass, binds receiver, skips field check.
  `OP_SUPER_INVOKE name argc` fuses super access + call. Compile errors: `super` outside a
  class or without a superclass (`has_superclass` on `ClassCompiler`).
- Further speedups (challenges): cache `init` lookup, inline caches (mono/polymorphic)
  for property access.
