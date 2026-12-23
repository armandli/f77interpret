# Front End: Scanner, Grammar, AST, Parser, Errors

Paraphrased from Crafting Interpreters ch. 4–6, 8, 16, 17, 21 and Appendices I–II.

## Contents
- Scanner (eager token list and on-demand)
- Grammar notation and precedence
- AST design and the Visitor pattern
- Recursive-descent parsing
- Pratt parsing
- Statements, declarations, desugaring
- Syntax error handling
- Grammar layout template

## Scanner

**Eager scanner (tree-walk front end)**
- State: `start` (first char of current lexeme), `current` (next char), `line`.
- Loop: `start = current; scan_token();` until end; append EOF token.
- Token = {type enum, lexeme, literal value, location}. Parser switches on the enum and
  never compares strings.
- Location: line number, or offset + length with line/column computed only when an error
  is printed (most tokens never need it).
- Helpers: `advance()`, `match(expected)` (conditional consume), `peek()`, `peek_next()`.
  Keep lookahead bounded and visible (two named peeks, not arbitrary distance).
- Single-char tokens via `switch`; two-char operators: consume first, `match` second
  (`!` vs `!=`).
- Long lexemes (comments, strings, numbers, identifiers) branch to dedicated routines.
- **Maximal munch**: longest match wins; `orchid` is one identifier, not `or` + `chid`.
  The scanner must not use parser context to split.
- **Keywords**: scan full identifier, then look up a keyword map (eager scanner) or a
  `switch` trie on first/second character plus tail compare (on-demand scanner; V8 does
  similar). Fails fast after 1–2 characters.
- Numbers: a `.` belongs to the number only when followed by a digit (`peek_next`).
  Leading `-` is a unary operator, not part of the literal.
- Use explicit ASCII class helpers (`is_digit`, `is_alpha`); locale-aware library
  functions accept non-ASCII digits/letters.
- Count newlines everywhere: in whitespace, multi-line strings, block comments.
- Literal conversion: eager scanner converts to runtime values; on-demand scanner leaves
  lexemes raw and the compiler converts (token stays a plain struct, no union).

**On-demand scanner (bytecode front end)**
- Compiler pulls one token at a time; only one token of lookahead needed; no token list.
- Token = {type, pointer into source, length, line}, returned by value: no allocation, no
  ownership. Source buffer must outlive every token.
- Lexical errors become `ERROR` tokens whose lexeme is the message; the parser reports
  them, so the scanner has no reporting path.

**Scanner errors**
- Report and still consume the offending character (else infinite loop); keep scanning to
  find more errors. Coalesce runs of invalid characters into one report.
- Unterminated string: report at start line.
- Non-regular lexical grammars exist (Python indentation, Haskell layout) and need state
  beyond a DFA. Contextual keywords and `>>` vs nested generics are classic hard cases.

## Grammar Notation and Precedence

- Lexical grammar: alphabet = characters (regular). Syntactic grammar: alphabet = tokens
  (context-free). Arbitrary nesting needs a CFG.
- Notation: `rule → body ;`, quoted terminals, lowercase nonterminals, UPPERCASE token
  classes (NUMBER, IDENTIFIER). Sugar: `|`, `( )`, `*`, `+`, `?` — all reducible to plain
  CFG.
- **Ambiguity** = one string, several trees ⟹ different results. Resolve with
  precedence (binding strength) and associativity (left, right, non-associative).
  Leaving an operator pair unordered makes mixing them a syntax error.
- **Stratify**: one rule per level, lowest at top; each rule matches its level or higher.
  Typical stack (low → high): assignment, or, and, equality, comparison, term (+ −),
  factor (* /), unary, call/postfix, primary.
- Binary levels as loops: `level → next ( op next )*` (left-assoc, no left recursion).
  Unary and assignment as right recursion.
- Floating point: associativity changes rounded results; choose deliberately.

## AST Design and the Visitor Pattern

- One base per syntactic category (`Expr`, `Stmt`), one subclass per alternative with
  typed fields; the host type system then rejects a `Stmt` where an `Expr` is expected.
- Nodes are data-only: shared by parser, resolver, interpreter, compiler; owned by none.
- Keep the token that best locates errors (operator, keyword, closing paren of a call).
- Keep `Grouping` nodes even though evaluation ignores them: `(a) = 1` must be rejected.
- Generate boilerplate node classes from a compact "Name : field list" description with a
  small script; commit the generated file.
- Node set of a complete small language — Expr: Assign, Binary, Call(callee, paren,
  args), Get, Grouping, Literal, Logical, Set, Super, This, Unary, Variable. Stmt: Block,
  Class(name, superclass?, methods), Expression, Function(name, params, body), If,
  Print, Return(keyword, value?), Var(name, initializer?), While.
- **Expression problem**: operations × types table. OO groups by type (new type easy, new
  operation touches every class); functional groups by operation (inverse). Visitor
  gives the functional layout in an OO language.
- Visitor: node `accept(v)` calls `v.visit_binary(*this)`; one visitor class per
  operation; generic result type per visitor. Use distinct method names, not overloads
  (overloads resolve statically). A generated visitor interface forces every new node
  into every pass.
- Debug printer: fully parenthesized prefix form, `(* (- 123) (group 45.67))`; doubles
  as a tree-shape test. RPN printer is a good exercise.

## Recursive-Descent Parsing

- Rule → function; terminal → match/consume; nonterminal → call; `|` → if/switch;
  `*`/`+` → loop; `?` → if.
- Helpers: `match(types...)`, `check(type)`, `advance()`, `peek()`, `previous()`,
  `is_at_end()`, `consume(type, message)`.
- Binary level:
  ```
  left = next()
  while match(ops): op = previous(); right = next(); left = Binary(left, op, right)
  return left
  ```
- `unary`: if prefix op, recurse into `unary`; else `call`. `primary`: literals,
  identifiers, `( expr )`; otherwise error "Expect expression."
- Predictive: choose branches from lookahead; keep it to one token. Language designers
  should avoid grammars that need unbounded lookahead.
- Calls: `call → primary ( "(" args? ")" | "." IDENT )*`; callee is any expression, so
  `f(1)(2)` chains. Cap argument count (e.g. 255) by reporting, not panicking.
- **Assignment (cover grammar)**: parse LHS as `or`-level expression; if next is `=`,
  parse RHS recursively (right-assoc), then convert: Variable → Assign, Get → Set;
  anything else → report "Invalid assignment target." (no unwind).
- Dangling else: parser eagerly binds `else` to the nearest `if`; do not encode it in
  the grammar (doubles most statement rules).
- The host call stack is the parser state; this shapes error recovery and limits nesting
  depth.

## Pratt Parsing (single-pass compiler)

- Rule table indexed by token type: `{prefix_fn, infix_fn, precedence}`. A token may
  have both (`-` unary and binary; `(` grouping and call).
- Core loop:
  ```
  parse_precedence(p):
    advance()
    prefix = rule(previous.type).prefix or error("Expect expression.")
    can_assign = p <= ASSIGNMENT
    prefix(can_assign)
    while p <= rule(current.type).precedence:
      advance(); rule(previous.type).infix(can_assign)
    if can_assign and match(EQUAL): error("Invalid assignment target.")
  expression(): parse_precedence(ASSIGNMENT)
  binary(): op = previous.type; parse_precedence(rule(op).precedence + 1); emit(op)
  unary():  op = previous.type; parse_precedence(UNARY); emit(op)
  ```
- `+1` on the right operand ⟹ left-assoc; same precedence ⟹ right-assoc.
- Adding an operator = one table row + emit case; the loop never changes.
- `can_assign` passed to every parse function: `a * b = c` must fail, `a.b = c` must
  work only at assignment precedence.
- Grouping emits nothing; it only resets precedence.
- Derived operators: `!=` → EQUAL+NOT, `>=` → LESS+NOT. Under IEEE NaN, `a <= b` ≠
  `!(a > b)`: decide whether that matters.

## Statements, Declarations, Desugaring

- `program → declaration* EOF`. Looping until EOF prevents silently dropping trailing
  tokens.
- `declaration → classDecl | funDecl | varDecl | statement`; `block → "{" declaration* "}"`.
  Control-flow bodies take `statement` only; a block is the escape hatch.
- Statement dispatch: switch on leading keyword; default is expression statement (an
  expression's first token is not distinctive).
- `for` desugars to `{ init; while (cond or true) { body; incr; } }` — no new node, no
  evaluator change.
- Error productions: grammar rules matching common mistakes (unary `+`, binary operator
  with no left operand) to emit a targeted message and parse the operand anyway.

## Syntax Error Handling

- Requirements: detect, never crash or hang; desirable: fast, many distinct errors,
  minimal cascades.
- Panic mode: report, set panic flag, unwind (exception in tree-walk; flag in single-pass
  compiler — no setjmp/longjmp), catch in `declaration()`, `synchronize()`: skip tokens
  until after `;` or before `class fun var for if while print return`; clear panic flag.
- While panicking, suppress further reports.
- Report with location: `[line N] Error at 'lexeme': message`, "at end" for EOF.
- Error function returns the error object; caller decides whether to throw.
- Entry point catches the sentinel, returns null/none; driver checks `had_error` and
  skips later phases. REPL resets flags per line.
- Error-message quality is where parser effort pays off.

## Grammar Layout Template

```
program     → declaration* EOF ;
declaration → classDecl | funDecl | varDecl | statement ;
statement   → exprStmt | forStmt | ifStmt | printStmt | returnStmt | whileStmt | block ;
expression  → assignment ;
assignment  → ( call "." )? IDENTIFIER "=" assignment | logic_or ;
logic_or    → logic_and ( "or" logic_and )* ;
logic_and   → equality ( "and" equality )* ;
equality    → comparison ( ( "!=" | "==" ) comparison )* ;
comparison  → term ( ( ">" | ">=" | "<" | "<=" ) term )* ;
term        → factor ( ( "-" | "+" ) factor )* ;
factor      → unary ( ( "/" | "*" ) unary )* ;
unary       → ( "!" | "-" ) unary | call ;
call        → primary ( "(" arguments? ")" | "." IDENTIFIER )* ;
primary     → literal | IDENTIFIER | "(" expression ")" | "this" | "super" "." IDENTIFIER ;
```

Layout rules: explicit precedence in rule order, lower first; postfix forms share one
rule; helper rules (`function`, `parameters`, `arguments`) keep main rules short.
