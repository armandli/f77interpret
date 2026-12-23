# Language Design and the Map of the Territory

Paraphrased from Crafting Interpreters ch. 1–3 and the Design Notes across the book.

## Contents
- Terminology and pipeline
- Implementation strategies
- Language-level decisions
- Design Notes (all chapters)

## Terminology and Pipeline

- "Language" = the specification; an implementation is one realization. Stack, bytecode,
  recursive descent are implementation details, not part of the language.
- **Scanning (lexing)**: characters → tokens. Whitespace and comments usually dropped
  (keep them if building a formatter or refactoring tool).
- **Parsing**: tokens → syntax tree (parse tree keeps every production; AST drops what
  later phases do not need). Parser reports syntax errors.
- **Static analysis**: *binding/resolution* maps each identifier use to its declaration
  and scope; static languages type-check here. Results go into AST attributes, a symbol
  table, or a new IR.
- **Front end** (scan + parse + analysis), **middle end** (IR + optimization),
  **back end** (codegen / execution).
- **IRs** (CFG, SSA, CPS, three-address code) decouple N source languages from M targets:
  N + M components instead of N × M compilers.
- **Optimizations** (names to know): constant folding/propagation, common subexpression
  elimination, loop-invariant code motion, global value numbering, strength reduction,
  scalar replacement of aggregates, dead-code elimination, loop unrolling. Lua and CPython
  do little compile-time optimization; their effort is in the runtime.
- **Code generation**: native machine code (fastest, per-ISA, register allocation and
  instruction selection) or **bytecode** (portable virtual ISA, usually 1-byte opcodes).
- **Virtual machine**: emulates the virtual ISA at runtime; portable wherever a C/C++
  compiler exists; slower than native because each instruction is simulated each time.
- **Runtime**: services available while the program runs: GC, type tags for runtime type
  tests, natives. Go links its runtime into each binary; Java/Python/JS keep it in a VM.

## Implementation Strategies

- **Single-pass compiler**: parse, analyze and emit in one pass with no AST
  (syntax-directed translation). Requires enough information at each point; cannot
  revisit code. Explains why Pascal requires declarations first and C needs forward
  declarations.
- **Tree-walk interpreter**: execute the AST directly. Fine for small/teaching languages;
  too slow for general-purpose ones (early Ruby; replaced by YARV bytecode in 1.9).
- **Transpiler**: emit source for another high-level language and reuse its toolchain
  (C and JS common; WASM now a lower-level target). Little analysis needed if source is a
  thin syntax over the target.
- **JIT**: compile to native at load time for the host CPU (HotSpot, CLR, JS engines);
  advanced JITs profile and recompile hot spots.
- **Compiler vs interpreter** is not binary: compiler = translates without running;
  interpreter = executes from source. Go does both (`go build`, `go run`); CPython is an
  interpreter with an internal bytecode compiler.
- **Scanner/parser generators** (Lex/Yacc, Bison, ANTLR) vs hand-written: both are fine;
  hand-written recursive descent gives better error messages and control. Production
  compilers (GCC, V8, Roslyn) use hand-written parsers.
- **Self-hosting** and **bootstrapping**: compile the compiler with another implementation
  once, then with itself.
- Plan from the book: write a simple, correct tree-walker first (leans on host runtime for
  memory and collections), then a bytecode VM that owns its arrays, tables, object layout
  and GC.

## Language-Level Decisions

- **Dynamic vs static typing**: static type systems are expensive to build; dynamic typing
  gets an interpreter running sooner, with type errors at runtime. Typing is a continuum:
  static languages still insert runtime checks (downcasts, Java's covariant array stores).
  Trade flexibility for confidence deliberately.
- **Memory management**: refcounting is simpler (early Perl/PHP/Python) but needs a
  tracing collector for cycles; refcounting and tracing are a continuum (generational
  write barriers resemble retain calls). Tracing GC is notoriously hard to debug: build a
  stress mode.
- **Null**: removing null helps static languages; in dynamic languages it is more trouble
  than it saves.
- **Numbers**: one double type is simple; integer/float split adds rules for promotion and
  division.
- **Strings**: harder than they look; see the String Encoding note.
- **Operators**: prefix, infix, postfix, mixfix (`?:`); some languages allow user-defined
  operators with fixity declarations.
- **Logical operators**: short-circuit; may return an operand rather than a bool.
- **Statements**: expression statement = expression + terminator, value discarded. A
  built-in `print` statement gives output before functions exist.
- **Functions**: argument (actual) vs parameter (formal); declaration vs definition in
  static languages; first-class functions; closures break the assumption that locals obey
  stack discipline.
- **Namespaces**: one namespace for functions and variables (Lisp-1) vs separate (Lisp-2).
- **Dispatch**: static (from declared type) vs dynamic (from runtime object).
- **Classes vs prototypes**: prototypes are more fundamental but users rebuild classes on
  top ("waterbed theory of complexity": complexity squeezed out of the language reappears
  in user code).
- **Scope**: lexical (binding determined by reading the source) is standard; dynamic scope
  (resolved by call chain) is not faster, despite past belief.
- **Implicit declaration** (assignment creates a variable: Python, Ruby, JS): typos silently
  create variables, adding an outer variable changes existing code, assigning to an outer
  variable needs extra syntax (`global`, `nonlocal`). Prefer explicit declaration.
- **Uninitialized variables**: default to nil, or make use-before-assignment an error
  (compile-time where possible).
- **Turing completeness** needs arithmetic, control flow, and unbounded memory; prove it by
  writing a Turing machine simulator in the language.

## Design Notes (all chapters, paraphrased)

- **What's in a Name?** A language name should be unused, pronounceable, searchable, and
  free of bad meanings in other cultures. Matters less than it seems.
- **Expressions and Statements**: everything-is-an-expression (Lisps, ML, Haskell, Ruby)
  needs a value for every construct (if → chosen branch, block → last expression, loop →
  designer's choice). Unifies constructs (block/comma, if/?:) but leaks implicit return
  values and creates precedence puzzles. Statements are the familiar choice.
- **Implicit Semicolons**: newline-as-terminator is harder than it looks (return value on
  the next line, a parenthesized next line, leading `-`). Approaches: Lua (grammar makes
  separators unnecessary), Go (insert after specific tokens), Python (newlines significant
  except in brackets or after `\`), JavaScript (insert only on parse error — bad idea).
  Only drop terminators with a clear rule that fits the grammar.
- **Logic Versus History**: C put bitwise `&`/`|` below `==` (`flags & M == F` bug). Keep
  familiar precedence where harmless; depart only where the gain justifies relearning.
- **Static and Dynamic Typing**: see above; each check moved to runtime buys flexibility
  at the price of a guarantee.
- **Spoonfuls of Syntactic Sugar**: spectrum from minimal (Lisp, Forth, Smalltalk) to heavy
  (Ruby, C++, Perl). Sugar is easy to add, hard to remove; desugaring keeps the back end
  small. Be parsimonious: sugar costs cognitive load.
- **Prototypes and Power**: rough metric power ≈ breadth × ease ÷ complexity. Cut
  complexity only if breadth and ease survive. Classes are worth it when users think in
  categories of objects.
- **Test Your Language**: a language needs a comprehensive test suite of programs written
  in the language with expected output and errors; it guards every implementation and
  every change.
- **Register-Based Bytecode**: register VMs (Lua ≥ 5.0) execute fewer instructions with no
  push/pop traffic (`add a b c`) but need a harder compiler. Stack VMs are simpler to
  compile to.
- **It's Just Parsing**: parsing technique matters less than people think; pick recursive
  descent, Pratt, or a generator and spend the effort on error messages.
- **String Encoding**: decide what a "character" is (code unit, code point, grapheme
  cluster) and the storage encoding (ASCII, UTF-8, UTF-16, UTF-32), trading memory, speed,
  and O(1) indexing. UTF-8 with a code-point API is a reasonable default.
- **Considering Goto Harmful**: Dijkstra — static text should mirror dynamic flow;
  Böhm–Jacopini — structured control flow suffices. Some patterns get awkward without goto.
- **Closing Over the Loop Variable**: does each iteration get a fresh binding? Iterator
  loops (for-each) argue yes; C-style loops are a judgment call (JS `let` creates one per
  iteration).
- **Generational Collectors**: most objects die young; collect a nursery often (usually by
  copying), promote survivors to an old generation collected rarely.
- **Novelty Budget**: each unfamiliar feature spends users' learning budget; be
  conservative with syntax, more adventurous with semantics.
