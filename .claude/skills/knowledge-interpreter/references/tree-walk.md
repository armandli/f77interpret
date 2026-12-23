# Tree-Walk Interpreter: Evaluation, State, Functions, Resolver, Classes

Paraphrased from Crafting Interpreters ch. 7–13.

## Contents
- Values and evaluation
- Runtime errors
- Statements, environments, scope
- Control flow
- Functions and natives
- Closures
- Static resolution pass
- Classes and inheritance

## Values and Evaluation

- One dynamic value type for every language value (host root object, or a tagged
  value). Map literal kinds to host types (nil, bool, double, string).
- Evaluator = visitor returning a value; `evaluate(e) = e.accept(*this)`.
- Literal → stored value; Grouping → evaluate inner; Unary → evaluate operand, then apply.
- Binary: evaluate left, then right (user-visible order; pin it in the spec), then check
  types, then compute.
- `+` overloaded (numbers add, strings concatenate): dispatch on checked operand types.
  Decide whether `"a" + 1` coerces.
- Comparisons return booleans; decide whether non-numbers/mixed types compare.
- Equality accepts any types, no coercion; handle nil before calling methods on it.
  IEEE NaN ≠ NaN: decide and document whether the language follows it.
- **Truthiness**: pick one rule (Ruby: only `false` and `nil` are falsey); alternatives
  (0, "", empty collections falsey) tend to be inconsistent.
- Division by zero: decide (runtime error, IEEE inf) explicitly.

## Runtime Errors

- Static errors (before execution) vs runtime errors (during) are distinct categories
  with distinct exit codes (65 vs 70).
- Check operand types before casting; throw a language runtime error carrying the token
  (location) and a message in the language's terms — never let the host's cast error
  escape.
- A runtime error aborts the current top-level statement; the REPL keeps running.
- Order matters: evaluating both operands before checking types decides which side effects
  happen before the error.
- Interpreter's public entry point catches runtime errors, reports, sets the flag.
- Keep one interpreter instance across REPL lines so globals persist.

## Statements, Environments, Scope

- Statement visitors return nothing. Expression statement evaluates and discards.
- **Environment** = map name → value plus `enclosing` pointer. Key by name string, not
  token, so all uses share one binding.
  - `define(name, v)`: current scope; redefinition allowed at global scope (REPL/script
    parity).
  - `get(name)`: walk outward; none left ⟹ runtime error "Undefined variable".
  - `assign(name, v)`: same walk; never creates a binding.
- Uninitialized declaration → nil, or make use-before-assignment an error.
- Global lookup at runtime allows a function body to reference a global defined later
  (mutual recursion) — static "undefined name" checks would forbid it.
- **Block scope**: new environment per block whose parent is the current one (parent-pointer
  "cactus stack"). `execute_block(stmts, env)`: save current, install new, run, restore
  in `finally` (RAII in C++) so errors also restore.
- Shadowing: inner declaration hides outer without changing it. "Delete names at block
  exit" is wrong: it destroys or clobbers the outer binding.
- Alternative to a mutable "current environment" field: pass env to every visit. The
  book chooses the field for brevity.
- Assignment is an expression returning the assigned value (right-assoc, lowest
  precedence). l-value = storage location, r-value = value.

## Control Flow

- Branching (skip ahead) vs looping (jump back). `if` evaluates only the chosen branch —
  the one place the "evaluate all subtrees" pattern breaks.
- Logical `and`/`or`: own node (`Logical`), own precedence levels (`or` < `and` <
  equality); evaluate left, decide, maybe evaluate right; return the deciding operand.
- `while`: straightforward. `for`: desugared by the parser.
- `break`: parse-time error outside loops; runtime jump to loop end (status value or
  exception in a tree-walker). `continue` in a desugared `for` must still run the
  increment.

## Functions and Natives

- Call evaluation: callee, then arguments left → right; check callee is callable (else
  runtime error), then arity — once at the call site, not inside each callable.
- Callable interface: `arity()`, `call(interp, args)`; implemented by user functions,
  natives, classes (construction), bound methods.
- Function object wraps the declaration node + closure environment; keep it out of the
  syntax classes so runtime does not leak into the front end.
- Per call: new environment whose parent is the **closure** (definition) environment,
  not the caller's; bind parameters by zipping with arguments. New env per call ⟹
  recursion works.
- No explicit return ⟹ nil.
- `return`: the book throws a control-flow exception without stack capture to unwind to
  the call; heavyweight. [C++] Prefer a returned completion status
  `{normal, return, break, continue} + value`.
- Natives: host callables bound in globals (e.g. `clock()`); the gateway to platform
  services; an FFI lets users add more.
- Function declaration binds the name in the current environment.

## Closures

- A closure = function + environment active at its declaration; outlives the enclosing
  call because the environment is heap-allocated and referenced.
- **Bug with mutable environments**: a closure created before a later `var` in the same
  block resolves a name to the new declaration on later calls. Root cause: dynamic name
  lookup through a mutable map where lexical scope says the binding is fixed.
- Fixes: persistent environments split at each declaration (Scheme-style; invasive) or
  **static resolution** (chosen).

## Static Resolution Pass

- Separate pass after parsing, before execution; runs only if parsing succeeded; O(n) in
  nodes; no side effects (no natives run), no control flow (visit both branches, each
  loop body once, both logical operands).
- Scope stack of maps name → ready flag; push for each block and function body;
  parameters declared + defined in the function scope.
- **Declare → resolve initializer → define**: reading a name whose flag is "not ready"
  ⟹ static error "Can't read local variable in its own initializer." Rejected
  alternatives: initializer sees outer shadowed var (confusing), or reads nil.
- Function names are defined before resolving the body (recursion); variables are not.
- Output: for each variable use, hop count to its scope, stored in a side table keyed
  by node identity. Missing entry ⟹ global; fall back to name lookup.
- Runtime: `get_at(depth, name)` / `assign_at(depth, name, v)` walk exactly `depth`
  ancestors. Assert the binding exists: resolver and interpreter now share a contract.
- Further static errors: duplicate local in one scope (globals may be redeclared),
  `return` at top level (track `FunctionType` saved/restored around bodies), `this`
  outside a class, `super` outside a subclass, returning a value from an initializer,
  class inheriting from itself. Candidate checks: unused locals, unreachable code,
  `break` outside loops.
- Next step (challenge): resolve each local to (depth, index) and store environments as
  arrays instead of maps.
- Many small passes are easier to maintain; one fused pass is faster.

## Classes and Inheritance

- `class Name { method* }`; methods reuse the function rule. Declare the class name,
  then build the runtime class, then assign — methods can refer to their own class.
- No `new`: calling a class constructs; class implements Callable; arity = initializer's.
- Instances: open field map; fields created on first set. Get: field first, then class
  method (fields shadow methods); missing ⟹ runtime error (not nil).
- Property set order: evaluate object, check it is an instance, evaluate value, store.
- Resolver does not resolve property names (dynamic); only the object expression.
- **Methods and `this`**: property access returning a method yields a **bound method**:
  new environment inside the method's closure defining `this` = receiver. Detached
  handles keep their receiver (Python-style, not JS call-site `this`). Resolver wraps
  methods in a scope declaring `this`; track `ClassType` to reject `this` outside classes.
- **Initializers**: allocate instance, bind and call `init(args)`. `init` always returns
  `this` (also for bare `return;` and direct `obj.init()` calls); returning a value from
  it is a static error. Mark initializers with a flag, not by name comparison at call time.
- **Inheritance**: `class B < A`. Superclass stored as a Variable expression so it
  resolves (local superclasses work). Static error: self-inheritance. Runtime error:
  superclass is not a class.
- Method lookup: own table, then recurse into superclass; subclass overrides shadow.
- **`super`** binds lexically to the superclass of the class *containing the method*,
  not the receiver's class (else grandchild calls loop to the wrong method). Implement:
  when a class has a superclass, an extra environment defines `super`; method closures
  capture it; at runtime read `super` at its resolved depth and `this` at depth − 1, bind,
  look up from the superclass. Static errors: `super` outside a class or in a class
  without a superclass (`ClassType::SUBCLASS`).
- Design extensions (challenges): metaclasses for static methods, getters, mixins/traits,
  BETA-style `inner()` dispatch.
