---
name: knowledge-interpreter
description: Reference knowledge for designing, implementing and reviewing programming-language interpreters, distilled from every chapter of Robert Nystrom's Crafting Interpreters. Covers pipeline architecture (scanner, parser, AST, resolver, tree-walk evaluator, bytecode compiler, stack VM, runtime), tree-walk vs bytecode trade-offs, precedence grammars, recursive descent and Pratt parsing, panic-mode error recovery, environments and scoping, call frames, closures and upvalues, classes, tagged unions and NaN boxing, string interning, hash tables, mark-sweep GC and profiling-driven optimization, with C++ notes. Use when user asks to "design the interpreter", "how should the evaluator or VM work", "add functions, closures or GC to the interpreter", "review the interpreter architecture", or when implementing a scanner, parser, resolver, evaluator, bytecode compiler or VM. Do NOT use for C++ formatting (use format-cpp), questions about using an existing language, or native backends such as LLVM codegen.
---

# Interpreter Knowledge

Source: *Crafting Interpreters* (Nystrom), Parts I–III and Appendices I–II, paraphrased.
Items marked **[C++]** or **[note]** are adaptations added here, not from the book.

## How to Apply

1. Name the phase the task touches; load only the matching reference file (map below).
2. Before writing code for a new phase, settle the decisions in **Architecture Decision**
   and **Feature → Machinery**; record non-obvious choices (e.g. in the project's ADR log).
3. Implement against the phase's practices in the reference file; when reviewing, cite
   the **Pitfalls** entry that a defect matches.
4. Verify with **Testing Practices**. A phase is not done until its debug printer and
   tests exist.

## Reference Map

| Task touches | Load |
|---|---|
| Terminology, pipeline map, language-design trade-offs, every Design Note | [references/language-design.md](references/language-design.md) |
| Scanner, grammar notation, AST, Visitor, recursive descent, Pratt, error recovery | [references/front-end.md](references/front-end.md) |
| AST evaluator, values, environments, control flow, functions, resolver, classes | [references/tree-walk.md](references/tree-walk.md) |
| Bytecode chunks, VM loop, single-pass compiler, locals, jumps, calls, closures, methods | [references/bytecode-vm.md](references/bytecode-vm.md) |
| Value layout, heap objects, strings, hash tables, GC, optimization | [references/runtime.md](references/runtime.md) |

## Pipeline

```
source ─scan→ tokens ─parse→ AST ─resolve→ AST + side tables
   ├─ tree-walk: evaluate AST directly (visitor over nodes)
   └─ bytecode: compile → chunk {code, constants, lines} → stack VM
runtime: values, heap objects, globals table, natives, GC
```

- Front end = scanner + parser (+ static analysis). Back end = execution/codegen.
- Every phase boundary is a data structure (tokens, AST, chunk). Keep those structures
  behavior-free; put behavior in the phase that consumes them.
- Static analysis writes results to a **side table keyed by node identity**, not into
  name-keyed runtime maps.

## Architecture Decision

| Approach | Pick when | Cost |
|---|---|---|
| Tree-walk interpreter | First implementation, spec exploration, small/DSL language, correctness over speed | Slow: node-per-syntax, pointer chasing, poor cache locality, virtual dispatch per node. Profiling cannot fix the model. |
| Bytecode compiler + stack VM | Performance matters (Lua, CPython, YARV pattern) | Compiler, disassembler, own memory management |
| Single-pass compiler (no AST) | Language needs little context (declare-before-use) | Cannot revisit code; analysis must fit one pass |
| Transpiler | Thin syntax over an existing target (C, JS, WASM) | Bound to target semantics |
| JIT / native | Hot code in dynamic languages | Per-ISA backend, register allocation; large effort |

Benchmark from the book: fib(40) ≈ 72 s in the tree-walker vs ≈ 0.5 s native. Target
for a bytecode VM: within ~2 orders of magnitude of native. Compiler vs interpreter is a
spectrum: CPython compiles to bytecode internally and is still "an interpreter".

## Feature → Machinery

| Language feature | Required machinery |
|---|---|
| Globals only | Name → value hash table (late binding allows forward references) |
| Block scope, shadowing | Environment chain (tree-walk) or compile-time slot indexes (VM) |
| Recursion | Fresh environment / call frame per call, never per declaration |
| Nested first-class functions reading outer locals | Closures: captured environment (tree-walk) or upvalues that move captured locals to the heap (VM) |
| Heap objects with unbounded lifetime | GC (tracing) or refcounting + cycle collector |
| Classes | Method table, bound methods, `this` as an implicit local/slot 0, initializer rules |
| Inheritance with `super` | Lexically resolved `super` (hidden local/upvalue), method lookup or copy-down |
| String equality at scale | Interning: equal content ⟹ same pointer |

**[note]** Drop machinery the language lacks. E.g. Fortran 77: no nested procedures, no
heap objects, static storage, by-reference arguments ⟹ no closures, no GC; resolve every
name statically to a slot/storage cell; frames hold references to caller storage.

## Core Practices

**Front end**
- Scanner: `start`/`current` cursors, one lexeme per iteration, maximal munch, keywords
  recognized after scanning a whole identifier, explicit ASCII class helpers (no locale).
- Every scanner/parser loop checks end-of-input; every error path still consumes input.
- Grammar: one rule per precedence level, lowest first; binary levels as loops
  (left-assoc), unary/assignment as right recursion. Never left-recursive rules in
  recursive descent.
- Separate `Expr` and `Stmt` hierarchies; data-only nodes; keep the operator/keyword
  token in each node for error locations; keep `Grouping` nodes (assignment needs them).
- Desugar in the parser (`for` → block + `while`) to keep the back end small.
- Declarations allowed only where statement lists are (top level, blocks); control-flow
  bodies take statements.
- Assignment: parse LHS as an expression, then on `=` validate it is an l-value
  ("Invalid assignment target") without entering panic mode.

**Errors**
- Detection separate from reporting: one reporter owns output and the `hadError` flag.
- Panic mode: report, unwind to the statement/declaration parser, skip to a boundary
  (after `;`, before a statement keyword), resume; suppress cascades while panicking.
- Report-and-continue (no unwinding) when the parser state is still valid (too many args).
- Skip later phases if an earlier phase reported errors. Distinct exit codes:
  64 usage, 65 static/syntax error, 70 runtime error (sysexits).
- Runtime errors in the language's terms, with source line; check types before casting.

**Semantics**
- Fix and document user-visible order: operands left → right, callee before arguments,
  object before value in property set.
- Decide truthiness, equality (mixed types, NaN), `+` overloading, division by zero
  explicitly; alternative implementations must match.
- Short-circuit `and`/`or` and branches need dedicated nodes/jumps; they return an
  operand, not a bool, if the language says so.
- Static checks a resolver should own: read of a local in its own initializer, duplicate
  local in one scope, `return` outside a function, `this`/`super` misuse, value returned
  from an initializer, class inheriting from itself.

**Execution (VM)**
- Move work to compile time: resolve locals to slots, upvalues to indexes; runtime does
  only loads/stores.
- Every expression nets +1 stack slot, every statement nets 0 (emit `POP` for expression
  statements).
- Forward jumps: emit with placeholder operand, backpatch; backward jumps computed directly.
- Call frames in a fixed array; each frame = {function/closure, ip, slot window into one
  value stack}; slot 0 = callee or receiver.

**Runtime**
- One allocation entry point (`reallocate`) so bytes can be counted for GC triggering.
- Every heap object starts with a common header {type, mark bit, next}; check type tag
  before each downcast.
- Any allocation may trigger GC: keep new objects reachable (push to VM stack) until linked.
- Profile before optimizing; benchmark suite with fixed-time batches.

## Pitfalls

| Symptom | Cause | Fix |
|---|---|---|
| Parser recursion never ends | Left-recursive rule | Rewrite as loop |
| Scanner hangs on bad char | Error path did not `advance()` | Always consume |
| `orchid` lexed as `or` + `chid` | No maximal munch | Scan identifier, then keyword lookup |
| Cascade of bogus errors | No synchronization | Panic mode at statement boundary |
| `a + b = c` accepted | Assignment allowed at wrong precedence | Pass `canAssign`; only at assignment level |
| Shadowed outer var clobbered | Block exit deletes names | New environment per block, restore on exit (also on error) |
| Closure sees later declaration | Runtime name lookup through mutable env | Static resolution to (depth) or slot |
| `var a = a;` reads nil/outer | Bound before initializer resolved | Declare (not-ready) → resolve init → define |
| `super` calls wrong method | Lookup from receiver's class | Bind `super` lexically to definer's superclass |
| Closures in loop share one var | No fresh binding per iteration | Decide per-iteration binding; close upvalues at scope end |
| Freed object still used | Allocation triggered GC on unrooted temp | Push temp to VM stack; GC stress mode |
| Value equality wrong | `memcmp` over tagged union padding | Compare tag, then payload per type |
| Hash probe never ends | Table allowed to fill | Max load 0.75; grow and rehash |
| Deleted key breaks lookups | Bucket cleared in open addressing | Tombstones |
| Error line off by one | `ip` already advanced | Use `ip - code - 1` |

## C++ Adaptations [C++]

- Tokens: `std::string_view` into a source buffer that outlives all tokens.
- AST: `std::unique_ptr` ownership; dispatch via virtual `accept` with distinct
  `visit_x` names, or `std::variant` + `std::visit`. Both reproduce the expression-problem
  trade-off: easy new operations, costly new node types.
- Environment restore: RAII guard (the book's `finally`).
- `return`/`break` in a tree-walker: the book unwinds with an exception (heavyweight);
  prefer a status value returned by `execute()`.
- Values: hand-tagged struct or `std::variant`; NaN boxing via `std::bit_cast`
  (`memcpy` in the book).
- Dispatch: `switch` in `for (;;)`; computed goto (`&&label`) is a GCC/Clang extension,
  keep the `switch` path for portability.
- `std::unordered_map` is separate chaining; acceptable first, but measure before
  replacing it with open addressing + power-of-two mask.
- Deep nesting: recursive descent and tree walking recurse on the host stack; cap nesting
  depth for adversarial input.

## Testing Practices

- **AST printer**: fully parenthesized prefix form, e.g. `(* (- 123) (group 45.67))`;
  use it in parser tests to assert tree shape.
- **Disassembler**: per instruction print offset, line (`|` when repeated), opcode name,
  operands; returns next offset so variable-length instructions work.
- **Execution trace** flag: print the value stack before each instruction.
- **Language test suite**: source programs with expected stdout, expected error text and
  exit code; cover every feature and error path; run on every change.
- **GC stress mode**: collect on every allocation to surface missing roots.
- **Resolver ↔ interpreter contract**: assert resolved depth/slot exists at runtime.
- **Benchmarks**: fixed-duration batches (higher = faster), print a result so work is not
  optimized away, keep a regression suite, profile before and after each optimization.
