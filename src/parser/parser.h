#ifndef F77INTERPRET_PARSER_PARSER_H
#define F77INTERPRET_PARSER_PARSER_H

#include <climits>
#include <cstddef>
#include <cstdint>

#include <complex>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <alias.h>
#include <ast.h>
#include <constant_array.h>
#include <constant_value.h>
#include <exception.h>
#include <source_map.h>
#include <symbol_table.h>
#include <token.h>
#include <typing.h>

namespace f77i {

// An expression subtree together with its F77 result type. depth is how
// deep walks over node recurse: one level per operand other than the left
// one of a binary operation, since walks follow those chains in a loop
// (fold_left_chain); the parser keeps it within MAX_NESTING (ADR-045).
struct Expr {
  s::unique_ptr<ASTNode> node;
  FunType type{TY::UNKNOWN};
  int depth = 0;
};

// Implied-DO variables in scope while checking a DATA item, with their
// current values when known.
using ConstEnv = s::vector<s::pair<s::string_view, s::optional<long long>>>;

// count consecutive DATA values or variables of one type and kind
struct DataRun {
  long long count;
  // the value of a run of values (r*c or a single c), whose range the
  // variables' kind is checked against; never merged with another run
  const ASTNode* value = nullptr;
  s::size_t size = 0;     // kind of a numeric variable
  TY type = TY::UNKNOWN;
  bool hollerith = false; // a Hollerith value initializes any type
  bool boz = false;       // a BOZ value initializes only INTEGER (ADR-041)
};

// Recursive-descent parser over the lexer's token vector; operators go by
// their precedence (parse_expr). A statement is the
// token run up to the next NEWLINE. The first error throws
// syntax_error("line N: ...") with N the 1-based physical line, or
// "path line N: ..." for a line the SourceMap places in an included file;
// there is no recovery. The returned tree holds string_views into the
// token values, so the source buffer the tokens point into must outlive it.
struct Parser {
  // Levels of nested expressions (parentheses, arguments, subscripts,
  // pending exponents) and implied DOs the parser accepts: it recurses once
  // per parenthesis, and the walks over the tree once per level
  // (Expr::depth). Deeper input is an error, not a stack overflow; the
  // measured depths are in ADR-045.
  static constexpr int MAX_NESTING = 512;

  // levels of the array bounds that follow from a later array's and are
  // folded in one recursion (Parser::bound_value)
  static constexpr int MAX_BOUND_CHAIN = 256;
  // what a reference that constant_value computes counts for among them
  static constexpr int VALUE_LEVELS = 32;

  // buckets of mFolded kept for the next expression
  static constexpr s::size_t MAX_FOLDED_BUCKETS = 1024;

  explicit Parser(const s::vector<Token>& tokens,
                  const SourceMap* map = nullptr);
  // the parser keeps a reference to the tokens: a temporary would dangle
  explicit Parser(s::vector<Token>&&, const SourceMap* = nullptr) = delete;

  s::unique_ptr<TransUnit> parse();

  // Interactive session (ADR-037): the tokens from index first to the end
  // are one block. A block starting with a SUBROUTINE, FUNCTION or BLOCK
  // DATA header holds whole units; any other block holds statements of the
  // session's implicit main program, whose DO loops and IF blocks close in
  // the block and whose label references resolve by its end. Returns the
  // block's top-level nodes, owned by the parser. On a syntax_error the
  // block is discarded and the session is as before it.
  s::vector<const ASTNode*> parse_block(s::size_t first);
  // Takes the last block back, whose nodes are deleted, for an error found
  // after it was parsed. Only once, and not after a syntax_error.
  void discard_block();
  const Prog* session() const { return mSession.get(); }

protected:
  enum class StmtKind : int { ASSIGNMENT, DO_LOOP, KEYWORD };
  // Checks run at END, when every specification statement of the unit is
  // known: a COMMON statement may follow the array bound that uses its
  // variable; an ASSIGN may follow the assigned GO TO using its variable.
  // In BLOCK DATA, a DATA variable must be in COMMON (BLOCK_DATA_COMMON).
  // An ENTRY may make the CHARACTER*(*) function of an earlier reference a
  // dummy (ASSUMED_FUNCTION), a CALL the ENTRY dummy passed as an argument
  // before its ENTRY a procedure (ENTRY_DUMMY), or any name passed without
  // a type under IMPLICIT NONE (UNTYPED_ARG). A variable in the arguments of
  // an intrinsic in an array bound need not be INTEGER (BOUND_ARG). Under
  // IMPLICIT NONE a name in a specification statement needs a type by END
  // (UNTYPED_NAME). An ENTRY may make an array A(*) a dummy (ASSUMED_SIZE).
  // EQUIVALENCE may join a name in SAVE to COMMON (SAVED_NAME).
  enum class DK : int {
    BOUND_VAR, ASSUMED_LENGTH, SAVED_BLOCK, ASSIGNED_GOTO, ASSIGNED_FORMAT,
    BLOCK_DATA_COMMON, LENGTH_VAR, AUTOMATIC, ASSUMED_FUNCTION, ENTRY_DUMMY,
    UNTYPED_ARG, BOUND_ARG, UNTYPED_NAME, ASSUMED_SIZE, SAVED_NAME,
  };
  // kind of program unit
  enum class UK : int { MAIN, SUBROUTINE, FUNCTION, BLOCK_DATA };
  // kind of open construct
  enum class CK : int { IF, DO, DO_WHILE };
  // kind of I/O statement
  enum class IOK : int {
    READ, WRITE, PRINT, OPEN, CLOSE, INQUIRE, REWIND, BACKSPACE, ENDFILE
  };
  // kind of statement label reference: a branch (GO TO, arithmetic IF,
  // alternate return), ERR=, END=, FMT=, ASSIGN or DO terminal
  enum class LR : int { BRANCH, ERR, END, FMT, ASSIGN, DO };
  // what an implied DO is in: DATA, an I/O list or an array constructor
  enum class LL : int { DATA, IO, ARRAY };
  // kind of labelled statement; only TARGET statements are branch targets
  enum class LK : int { TARGET, FORMAT, ELSE, ELSE_IF, ENTRY, NOT_EXECUTABLE };

  // What one symbol table lookup tells about a name.
  struct NameInfo {
    FunType type;
    bool is_array;
    bool stmt_func;
    bool param;      // PARAMETER constant
    // named in an EXTERNAL or INTRINSIC statement, or referenced as a
    // function or subroutine
    bool procedure;
    bool subroutine; // named by a CALL or a SUBROUTINE interface
    // NAME(...) references the intrinsic NAME if there is one: the name is
    // not EXTERNAL, a dummy, a statement function, an array, a PARAMETER or
    // in COMMON
    bool may_be_intrinsic;
  };

  struct Deferred {
    const Token* at;
    s::string_view name;
    DK kind;
  };

  // A block IF, DO or DO WHILE whose end has not been seen yet; statements
  // go to body, the IF's current block or the loop's body.
  struct Construct {
    CmpStmt* body;
    ASTNode* node;          // the If, Do or DoWhile
    const Token* at;        // first token of the opening statement
    s::string_view var;     // DO variable, empty for IF and DO WHILE
    int terminal;           // DO terminal label, or kInvalidLabel
    int block;              // Block of the loop body or current IF branch
    int outer;              // Block of the whole IF (its branches' parent)
    CK kind;
  };

  // A body statements may branch within: the unit body, a DO body, a whole
  // IF or one branch of it. enter and exit number the opening and closing
  // in order, so a block contains another iff its interval contains the
  // other's: an O(1) test. Lines, not tokens: an interactive session's
  // token vector grows.
  struct Block {
    const char* what;       // "DO loop", "IF block", ...
    int line;
    int parent;
    int enter;
    int exit;               // INT_MAX while open
  };

  struct LabelDef {
    int line;
    int block;
    int shared;             // see define_label
    LK kind;
  };

  struct LabelRef {
    const Token* at;
    int label;
    int block;
    LR kind;
  };
  static_assert(sizeof(Block) <= 24 and sizeof(LabelDef) <= 16 and
                sizeof(LabelRef) <= 24);

  struct PendingEntry {
    const Token* at;
    Entry* node;
  };

  // an EQUIVALENCE group and a copy of the '(' opening it: an interactive
  // session keeps the groups of earlier blocks, not their tokens
  struct PendingEquivalence {
    Token at;
    Equivalence* node;
  };

  // A function reference or CALL that another unit of the file may define;
  // a reference to an intrinsic function is none.
  struct GlobalRef {
    const Token* at;
    FunType type;           // the reference's result type, VOID for CALL
    bool call;
    // a CALL of a gfortran intrinsic subroutine (not EXTERNAL): it names
    // nothing global unless the file defines the subroutine
    bool gnu_intrinsic;
  };
  static_assert(sizeof(GlobalRef) <= 32);

  // A name of the file's global namespace: a unit or ENTRY name (kind
  // PROGRAM, SUBROUTINE, FUNCTION or BLOCK DATA; name empty for a blank
  // BLOCK DATA) or, kind nullptr, a COMMON block name.
  struct GlobalName {
    s::string_view name;
    const Token* at;
    const char* kind;
  };

  // Parse state of the program unit being parsed.
  struct UnitState {
    s::vector<Deferred> deferred;
    // open constructs, innermost last; body is the unit's body
    s::vector<Construct> constructs;
    s::vector<PendingEntry> entries;  // checked and typed at END
    s::vector<Block> blocks;          // blocks[0] is the unit body
    s::vector<LabelRef> label_refs;   // checked at END
    // EQUIVALENCE groups, whose items are retyped at END: a later type
    // statement may type their names (gfortran)
    s::vector<PendingEquivalence> equivalences;
    // PARAMETERs typed implicitly, which a later IMPLICIT must not retype
    s::vector<s::string_view> implicit_params;
    uset<s::string> common_blocks;  // SymbolTable keys; "" is blank common
    uset<s::string> entry_names;    // SymbolTable keys of ENTRY names
    uset<s::string> assigned;       // SymbolTable keys of ASSIGN targets
    uset<s::string> do_vars;        // SymbolTable keys of active DO variables
    umap<int, int> do_terminals;    // open labelled DO loops per terminal
    umap<int, LabelDef> labels;     // statement labels of the unit
    // SymbolTable keys of statement functions: references check their
    // arguments against the dummies
    umap<s::string, const StmtFunc*> stmt_funcs;
    s::string_view name;            // name of the unit, empty for main
    s::string_view function;        // result variable of a FUNCTION
    CmpStmt* body = nullptr;
    // DATA check steps left for the whole unit: bounds the cost of many
    // large DATA statements; past it their checks are left to the
    // interpreter
    long long data_steps = 500000;
    s::uint32_t implicit_letters = 0;  // bit i: letter 'A' + i was given a type
    s::size_t first_ref = 0;     // the unit's first entry of mGlobalRefs
    int clock = 0;               // next Block::enter / Block::exit number
    UK kind = UK::MAIN;
    bool executable = false;     // an executable statement was seen
    bool implicit_open = true;   // only IMPLICIT, PARAMETER, FORMAT so far
    bool implicit_none = false;
    bool interface = false;      // an INTERFACE body: specifications only
    // a COMMON or EQUIVALENCE statement, or a type or DIMENSION statement
    // for a name in one, since the last check_storage: an interactive
    // session rechecks storage only after blocks that may change it
    bool storage_changed = false;
  };

  // An interactive session's main program before a block.
  struct SessionBefore {
    SymbolTable symbols;
    UnitState state;
    s::size_t statements;
  };

  // What bound_value knows of an array bound that is an expression.
  struct BoundInfo {
    s::vector<const ASTNode*> users;  // the bounds whose folding used it
    s::optional<long long> value;     // nullopt: not constant, or not yet
    bool folded = false;              // value is what it folds to
  };
  struct BoundCache {
    umap<const ASTNode*, BoundInfo> bounds;
    // the bounds that use a name which was neither an array nor a PARAMETER
    umap<s::string, s::vector<const ASTNode*>> names;
    // those found unknown while a dummy argument of the statement function
    // being parsed hides an intrinsic
    s::vector<const ASTNode*> hidden;
  };

  // An operator of parse_expr whose right operand is not complete.
  struct Pending {
    Expr left;            // without a node for a sign or .NOT.
    const Token* at;      // the operator
    const Token* start;   // of left
    int level;            // the loosest operator its right operand may hold
  };

  // What the arguments of a procedure may be. Those of an intrinsic one have
  // keywords: those of dummies, if there are any (an intrinsic subroutine or a
  // function of an array), or of argument_place, or, of MAX and its like
  // (many), A1, A2 and so on.
  struct ArgRules {
    s::span<const DummyInfo> dummies;
    s::size_t boz = 0;      // leading arguments that may be a BOZ constant
    BareArg bare = BareArg::PROCEDURE;
    bool intrinsic = false;
    bool many = false;
    bool alt_returns = false;
  };

  // One level of the parser's recursion into an expression or implied DO
  // list; what names the construct in the error past MAX_NESTING levels
  // below the statement's outermost one.
  struct NestingGuard {
    NestingGuard(Parser& parser, const Token& at, s::string_view what)
      : parser(parser)
    {
      if (parser.mNesting > MAX_NESTING) parser.too_deep(at, what);
      ++parser.mNesting;
    }
    ~NestingGuard() { --parser.mNesting; }
    NestingGuard(const NestingGuard&) = delete;
    NestingGuard& operator=(const NestingGuard&) = delete;

    Parser& parser;
  };

  const Token& tok(s::size_t i) const {
    return i < mTokens.size() ? mTokens[i] : mEof;
  }
  const Token& peek() const { return tok(mPos); }
  bool at(TT type) const { return mPos < mEnd and peek().type == type; }
  bool accept(TT type) {
    if (not at(type)) return false;
    ++mPos;
    return true;
  }
  const Token& expect(TT type, s::string_view what) {
    if (not at(type))
      error(peek(), "expected " + s::string(what) + ", found " +
            (mPos < mEnd ? "'" + s::string(peek().value) + "'"
                         : s::string("end of statement")));
    return tok(mPos++);
  }
  void close_paren() { expect(TT::RPAREN, "')'"); }
  s::string_view expect_name(s::string_view what);
  // Index of the RPAREN matching the LPAREN at lparen, or mEnd if
  // unbalanced.
  s::size_t matching_paren(s::size_t lparen) const {
    int depth = 0;
    for (s::size_t i = lparen; i < mEnd; ++i) {
      if (tok(i).type == TT::LPAREN) ++depth;
      else if (tok(i).type == TT::RPAREN and --depth == 0) return i;
    }
    return mEnd;
  }
  // whether the group opened at lparen has a token of type outside the
  // parentheses and brackets in it
  bool group_has(TT type, s::size_t lparen) const {
    int depth = 0;
    for (s::size_t i = lparen; i < mEnd; ++i) {
      TT t = tok(i).type;
      if (t == TT::LPAREN or t == TT::LBRACKET) ++depth;
      else if (t == TT::RPAREN or t == TT::RBRACKET) {
        if (--depth == 0) return false;
      } else if (t == type and depth == 1) return true;
    }
    return false;
  }
  bool group_has_colon(s::size_t lparen) const {
    return group_has(TT::COLON, lparen);
  }
  // an implied DO rather than an expression in parentheses
  bool has_equals(s::size_t lparen) const {
    return group_has(TT::EQUALS, lparen);
  }
  bool has_top_level(TT type, s::size_t from) const {
    int depth = 0;
    for (s::size_t i = from; i < mEnd; ++i) {
      TT t = tok(i).type;
      if (t == TT::LPAREN or t == TT::LBRACKET) ++depth;
      else if (t == TT::RPAREN or t == TT::RBRACKET) --depth;
      else if (t == type and depth == 0) return true;
    }
    return false;
  }
  // the end of (/ ... /)
  bool at_slash_end() const {
    return at(TT::SLASH) and tok(mPos + 1).type == TT::RPAREN;
  }
  // "line N" for the 1-based physical line N, or where an include put it
  s::string where(int line) const {
    return line_text(mMap, line);
  }
  [[noreturn]] void error(const Token& t, s::string_view msg) const {
    throw syntax_error(where(t.lno + 1) + ": " + s::string(msg));
  }
  [[noreturn]] void unexpected(const Token& t) const {
    if (t.type == TT::NEWLINE) error(t, "unexpected end of statement");
    if (t.type == TT::END_OF_FILE) error(t, "unexpected end of file");
    error(t, "unexpected '" + s::string(t.value) + "'");
  }
  [[noreturn]] void too_deep(const Token& t, s::string_view what) const {
    error(t, s::string(what) + " nested too deeply (limit " +
          s::to_string(MAX_NESTING) + ")");
  }
  // walks over e recurse e.depth levels
  void check_depth(const Expr& e, const Token& at) const {
    if (e.depth > MAX_NESTING) too_deep(at, "expression");
  }
  [[noreturn]] void unsupported(const Token& t) const {
    error(t, "unsupported statement '" + s::string(t.value) + "'");
  }

  bool next_statement();
  void begin_statement();
  void end_statement() {
    if (mPos != mEnd) unexpected(peek());
    mPos = tok(mEnd).type == TT::NEWLINE ? mEnd + 1 : mEnd;
  }
  static int label_value(s::string_view text);
  // Blanks in the label field are insignificant (F77 3.4).
  int parse_label(const Token& t) const {
    int value = label_value(t.value);
    if (value < 0)
      error(t, "invalid statement label '" + s::string(t.value) + "'");
    return value;
  }
  int parse_label_ref(LR kind);
  void add_label_ref(const Token& t, int value, LR kind) {
    if (kind != LR::DO)
      mUnit.label_refs.push_back(
          LabelRef{&t, value, current_block(), kind});
  }
  s::vector<int> parse_label_list(LR kind);
  // block is the Block the labelled statement is in (for an END IF the
  // one around its IF), shared the outermost DO body sharing the label as
  // terminal, else block
  void define_label(int label, int line, int block, int shared, LK kind) {
    auto [it, inserted] = mUnit.labels.try_emplace(
        label, LabelDef{line, block, shared, kind});
    if (not inserted)
      throw syntax_error(where(line) + ": duplicate statement label " +
                         s::to_string(label) + " (first at " +
                         where(it->second.line) + ")");
  }
  // a unit header's label is in the unit but not a branch target
  void define_header_label(int label, int line) {
    if (label != kInvalidLabel)
      define_label(label, line, 0, 0, LK::NOT_EXECUTABLE);
  }
  void check_labels() const;
  void check_label_ref(const LabelRef& ref, const LabelDef& def) const;
  static const char* label_kind_name(LK kind);
  static const char* label_ref_name(LR kind);
  int open_block(const char* what, int line, int parent) {
    int id = static_cast<int>(mUnit.blocks.size());
    mUnit.blocks.push_back(Block{what, line, parent, mUnit.clock++, INT_MAX});
    return id;
  }
  void close_block(int block) { mUnit.blocks[block].exit = mUnit.clock++; }
  // block a is block b or contains it
  bool contains(int a, int b) const {
    const Block& x = mUnit.blocks[a];
    const Block& y = mUnit.blocks[b];
    return x.enter <= y.enter and y.exit <= x.exit;
  }
  StmtKind classify() const;

  bool subprogram() const {
    return mUnit.kind == UK::SUBROUTINE or mUnit.kind == UK::FUNCTION;
  }
  void begin_unit(
      SymbolTable& table,
      const s::vector<s::string_view>& dummies,
      s::string_view function,
      UK kind);
  void finish_unit() {
    check_unit();
    finish_entries();
    mSymbols = nullptr;
  }
  void check_unit();
  void finish_entries();
  void retype_equivalenced();
  void check_equivalenced(const ASTNode* item, const Token& at) const;
  uset<s::string> equivalent_to_common() const;
  void check_storage();
  [[noreturn]] void assumed_size_error(const Token& name) const;
  // sym got a type or bounds: the size of its storage
  void note_storage(const Symbol& sym) {
    if (sym.in_common or sym.equivalenced) mUnit.storage_changed = true;
  }
  // a name in a specification statement; an interactive session may still
  // give it a type in a later block
  void note_untyped(const Token& at, s::string_view name) {
    if (mUnit.implicit_none and not (mSession and mUnit.kind == UK::MAIN))
      mUnit.deferred.push_back(Deferred{&at, name, DK::UNTYPED_NAME});
  }
  // a name in COMMON, EQUIVALENCE, DATA or SAVE; an IMPLICIT length may make
  // it automatic, which none of them allows
  void note_specified(const Token& at, s::string_view name) {
    note_untyped(at, name);
    if (mSymbols->type_of(name).varlen)
      mUnit.deferred.push_back(Deferred{&at, name, DK::AUTOMATIC});
  }
  s::optional<long long> storage_size(
      s::string_view name,
      const Token& at) const;
  s::optional<long long> storage_offset(
      const ASTNode* item,
      const Token& at) const;
  bool at_unit_header() const;
  void check_unit_name(
      const Token& name,
      s::string_view what,
      bool result = false) const;
  void check_order(const Token& start, StmtKind stmt) const;
  // A later type statement must agree, a later ENTRY or CALL must not name
  // a variable.
  void note_use(s::string_view name) {
    Symbol& sym = mSymbols->declare(name);
    sym.used = true;
    if (mExecStmt and mStmtName.empty()) sym.exec_used = true;
  }
  // The bare argument of an intrinsic. gfortran accepts P(X) = KIND(A), then
  // DIMENSION A(3) or PARAMETER (A = 1.0).
  void note_value_arg(s::string_view name) {
    if (mParamValue) mSymbols->declare(name).inquired = true;
    else if (mExecStmt and mStmtName.empty()) note_use(name);
    else mSymbols->declare(name).value_arg = true;
  }
  // a bare name passed as an actual argument: unless it is a procedure, a
  // later ENTRY must not make it a dummy (DK::ENTRY_DUMMY)
  void note_arg_use(s::string_view name) {
    if (mExecStmt and mStmtName.empty() and subprogram())
      mSymbols->declare(name).exec_used = true;
  }
  void check_recursion(const Token& name) const;
  // a CALL or a reference to a function that is no intrinsic; the mark
  // serves a later type statement or ENTRY
  void note_call(const Token& name) {
    if (not mUnit.executable or subprogram())
      mSymbols->declare(name.value).called = true;
  }
  void check_call(const Token& name) const;
  void check_function_ref(const Token& name) const;
  void note_passed(const Token& name, const NameInfo& info);
  void check_passed(
      const Token& name,
      s::optional<s::reference_wrapper<const IntrinsicInfo>> intrinsic) const;
  // a dummy procedure is not a global name
  void add_global_ref(
      const Token& name,
      FunType type,
      bool call,
      bool gnu_intrinsic)
  {
    auto sym = mSymbols->find(name.value);
    if (not (sym and sym->get().dummy))
      mGlobalRefs.push_back(GlobalRef{&name, type, call, gnu_intrinsic});
  }
  void check_global_refs(const TransUnit& root) const;
  // interface bodies declare procedures, they define no global names
  void add_global_name(s::string_view name, const Token& at,
                       const char* kind)
  {
    if (not mInterface) mGlobalNames.push_back(GlobalName{name, &at, kind});
  }
  void check_global_names() const;
  // IMPLICIT NONE: a name in an executable statement needs a type
  // (gfortran: "Symbol 'x' has no IMPLICIT type", "Function 'f' has no
  // IMPLICIT type")
  void check_typed(
      const Token& name,
      FunType type,
      bool function = false) const
  {
    if (mExecStmt and mUnit.implicit_none and type.type == TY::UNKNOWN)
      error(name, s::string(function ? "function '" : "symbol '") +
            s::string(name.value) + "' has no IMPLICIT type");
  }
  s::unique_ptr<ASTNode> parse_unit();
  s::unique_ptr<ASTNode> parse_unit_kind();
  s::unique_ptr<ASTNode> parse_program();
  s::unique_ptr<ASTNode> parse_subroutine();
  s::unique_ptr<ASTNode> parse_function();
  s::unique_ptr<ASTNode> parse_block_data();
  s::unique_ptr<ASTNode> parse_implicit_main();
  s::vector<const ASTNode*> parse_session_units();
  s::vector<const ASTNode*> parse_session_statements();
  void parse_body(CmpStmt& body, bool header);
  bool at_end_statement() const;
  void check_end_statement() const;
  s::vector<s::string_view> parse_dummy_args(bool alt_returns);
  bool is_function_header() const;
  s::size_t type_keyword_end(s::size_t i) const;

  NameInfo resolve(s::string_view name) const;
  s::optional<s::reference_wrapper<const IntrinsicInfo>> intrinsic_of(
      s::string_view name,
      const NameInfo& info) const;
  // as intrinsic_of, the extension functions included
  s::optional<s::reference_wrapper<const IntrinsicInfo>> any_intrinsic_of(
      s::string_view name,
      const NameInfo& info) const
  {
    auto intrinsic = intrinsic_of(name, info);
    return intrinsic or not info.may_be_intrinsic ? intrinsic
                                                  : find_gnu_intrinsic(name);
  }
  bool is_stmt_arg(s::string_view name) const;

  void parse_statement();
  s::unique_ptr<ASTNode> parse_keyword_statement();
  s::unique_ptr<ASTNode> parse_consequent();
  s::unique_ptr<ASTNode> parse_assignment();
  s::unique_ptr<ASTNode> parse_stmt_func(s::string_view name, FunType type);

  // specification statements (parser_spec.cpp)
  bool parse_specification(CmpStmt& body);
  void parse_type_decl(CmpStmt& body);
  // auto_length: a CHARACTER*(expr) length may be non-constant in a
  // subprogram
  FunType parse_type_spec(bool auto_length);
  FunType parse_length(TY type, bool auto_length);
  s::unique_ptr<ASTNode> reparse_length(s::size_t first);
  s::vector<s::unique_ptr<ASTNode>> parse_bounds(
      const Token& name,
      bool common);
  void check_bound(const ASTNode* bound, const Token& name, bool common);
  void check_spec_expr(
      const ASTNode* expr,
      const Token& at,
      DK own,
      DK argument);
  void set_dims(const Token& name, const s::vector<ASTNode*>& dims);
  void parse_dimension(CmpStmt& body);
  void parse_interface(CmpStmt& body);
  void declare_interface(const Interface& node, const Token& at);
  void parse_common(CmpStmt& body);
  void parse_parameter(CmpStmt& body);
  s::shared_ptr<const ConstantArray> param_array(
      const Token& name,
      const s::vector<ASTNode*>& dims,
      const ASTNode& value,
      FunType type) const;
  void parse_equivalence(CmpStmt& body);
  void parse_data(CmpStmt& body);
  void check_storage_name(const Token& name, s::string_view stmt) const;
  s::unique_ptr<ASTNode> parse_data_values(
      s::vector<s::unique_ptr<ASTNode>> variables,
      const Token& start,
      int label);
  s::unique_ptr<ASTNode> parse_data_object();
  Expr parse_data_element(const Token& name, FunType type);
  s::unique_ptr<ASTNode> parse_data_constant();
  // The variable of one in an I/O list may be REAL or DOUBLE PRECISION, and
  // only in DATA the limits must be constant.
  s::unique_ptr<ASTNode> parse_implied_do(
      s::unique_ptr<ASTNode> (Parser::*item)(),
      LL list);
  Expr parse_designator(bool data);
  s::unique_ptr<ASTNode> parse_implicit();
  s::unique_ptr<ASTNode> parse_external();
  s::unique_ptr<ASTNode> parse_intrinsic();
  s::unique_ptr<ASTNode> parse_save();

  // constant expressions and DATA checks (parser_const.cpp)
  const ASTNode* non_constant(
      const ASTNode* node,
      const ConstEnv& env = {}) const;
  // The same where a constant must be: finds the values of the references to
  // functions of arrays in node.
  const ASTNode* not_constant(
      const ASTNode* node,
      const Token& at,
      const ConstEnv& env = {}) const;
  bool uses_arrays(const ASTNode& expr) const;
  bool find_value(const Call& call, const ConstEnv& loops) const;
  ConstantEnv constant_env(
      const Token& at,
      s::function<s::optional<long long>(s::string_view)> loop) const;
  s::optional<ConstantValue> param_element(
      const Indexing& element,
      const Token& at,
      const ConstEnv& env = {}) const;
  const Var* find_no_param(const ASTNode* node) const;
  s::string non_constant_reason(const ASTNode* node) const;
  s::optional<long long> const_int(
      const ASTNode* node,
      const Token& at,
      const ConstEnv& env = {}) const;
  FunType kind_type(const ASTNode* node) const;
  s::vector<const ASTNode*> open_nodes(const ASTNode* node) const;
  const ASTNode* kind_argument(const Call& call) const;
  FunType tried_type(const ASTNode* node, s::size_t size) const;
  bool same_kinds(const ASTNode* node) const;
  void fold_bounds(const Var& var, const Token& at) const;
  s::optional<long long> kind_free_int(
      const ASTNode* node,
      const Token& at) const;
  // a folded INTEGER value outside INTEGER*kind
  [[noreturn]] void int_overflow(const Token& at, s::size_t kind) const {
    error(at, "constant expression exceeds the range of INTEGER*" +
          s::to_string(kind));
  }
  [[noreturn]] void real_overflow(const Token& at, FunType type) const {
    error(at, "constant expression exceeds the range of " + type_text(type));
  }
  s::optional<long long> int_operation(
      const BinaryOp& op,
      s::optional<long long> l,
      s::optional<long long> r,
      const Token& at) const;
  s::optional<double> const_real(const ASTNode* node, const Token& at) const;
  s::optional<double> fold_real_intrinsic(
      const Call& call,
      const Token& at) const;
  s::optional<double> real_intrinsic_value(
      const Call& call,
      s::span<const double> x,
      const Token& at) const;
  s::optional<double> real_operation(
      const BinaryOp& op,
      s::optional<double> l,
      s::optional<double> r,
      const Token& at) const;
  s::optional<s::complex<double>> const_complex(
      const ASTNode* node,
      const Token& at) const;
  s::optional<s::complex<double>> complex_operation(
      const BinaryOp& op,
      s::optional<s::complex<double>> l,
      s::optional<s::complex<double>> r) const;
  bool constant_inquiry(
      const Call& call,
      const IntrinsicInfo& intrinsic) const;
  s::optional<long long> inquiry(
      const Call& call,
      const IntrinsicInfo& intrinsic) const;
  s::optional<long long> type_inquiry(
      const Call& call,
      const IntrinsicInfo& intrinsic) const;
  s::optional<long long> dimension_inquiry(const Call& call, long long k) const;
  s::optional<long long> fold_char_inquiry(const Call& call) const;
  s::optional<long long> int_intrinsic_value(
      const Call& call,
      s::span<const long long> values,
      const Token& at) const;
  s::optional<long long> fold_intrinsic(
      const Call& call,
      const Token& at,
      const ConstEnv& env) const;
  s::optional<long long> bound_value(
      const ASTNode* bound,
      const Token& at) const;
  s::optional<long long> fold_bound_chain(
      const ASTNode* bound,
      const Token& at) const;
  s::optional<long long> fold_bound(
      const ASTNode* bound,
      const Token& at) const;
  void keep_bound(const ASTNode* bound, s::optional<long long> value) const;
  int scan_bound(const ASTNode* bound) const;
  void forget_bounds(s::string_view name);
  static void forget_values(const ASTNode* bound);
  void forget_hidden_bounds();
  s::optional<long long> array_size(const Symbol& sym, const Token& at) const;
  void check_data_item(
      const ASTNode* item,
      const ConstEnv& active,
      const Token& at) const;
  // see data_subscripts
  struct DataSubscripts {
    long long first;
    long long last;
    long long count;
  };
  s::optional<s::vector<long long>> data_vector(
      const ASTNode* index,
      const Token& at) const;
  s::optional<DataSubscripts> data_subscripts(
      const ASTNode* index,
      const Bound& bound,
      const ConstEnv& env,
      const Token& at) const;
  s::optional<long long> data_count(
      const Indexing& element,
      const ConstEnv& env,
      const Token& at) const;
  void check_data_element(
      const Indexing& element,
      const ConstEnv& env,
      const Token& at) const;
  // What check_constants knows of a part of an expression.
  struct Folded {
    s::optional<double> real() const {
      return n ? s::optional(static_cast<double>(*n)) : x;
    }
    s::optional<s::complex<double>> complex() const {
      s::optional<double> re = real();
      return re ? s::optional(s::complex<double>(*re)) : z;
    }

    s::optional<s::complex<double>> z;  // value of a COMPLEX part, if folded
    s::optional<long long> n;  // of an INTEGER one
    s::optional<double> x;     // of a REAL or DOUBLE PRECISION one
    bool constant = false;
    bool called = false;       // holds an intrinsic reference
  };
  // a node check_constants has yet to visit or, when ready, to fold
  struct FoldTask {
    const ASTNode* node;
    s::size_t operands;  // whose values are the last of mFoldValues
    bool ready;
    bool reads;          // its folding reads mFolded
  };
  void check_constants(
      const ASTNode* root,
      const Token& at,
      bool strict) const;
  Folded fold_node(
      const ASTNode* node,
      s::span<const Folded> parts,
      const Token& at,
      bool strict) const;
  Folded fold_leaf(const ASTNode* node, const Token& at) const;
  void set_value(Folded& out, const ASTNode* node, const Token& at) const;
  // what the check_constants under way found for node, if it did
  s::optional<s::reference_wrapper<const Folded>> folded(
      const ASTNode* node) const
  {
    if (mFolded.empty()) return s::nullopt;
    auto it = mFolded.find(node);
    if (it == mFolded.end()) return s::nullopt;
    return s::cref(it->second);
  }
  Folded check_operation(
      const BinaryOp& op,
      const Folded& l,
      const Folded& r,
      const Token& at,
      bool strict) const;
  void check_const_range(
      const ASTNode* value,
      FunType target,
      const Token& at,
      s::string_view what) const;
  void check_data_bounds(
      const ASTNode* item,
      const ConstEnv& env,
      const Token& at,
      bool corners);
  s::optional<s::vector<DataRun>> data_runs(
      const ASTNode* item,
      const ConstEnv& env,
      const Token& at);
  void check_data_lists(
      const s::vector<s::unique_ptr<ASTNode>>& variables,
      const s::vector<s::unique_ptr<ASTNode>>& values,
      const Token& at);

  // control flow (parser_control.cpp)
  CmpStmt& current_body() {
    return mUnit.constructs.empty() ? *mUnit.body
                                    : *mUnit.constructs.back().body;
  }
  int current_block() const {
    return mUnit.constructs.empty() ? 0 : mUnit.constructs.back().block;
  }
  bool ends_do_loop() const {
    return mLabel != kInvalidLabel and mUnit.do_terminals.contains(mLabel);
  }
  // GO TO, RETURN, STOP, PAUSE, END, DO, block IF statements and
  // specification statements other than DATA cannot end a DO loop
  // (gfortran -std=legacy accepts arithmetic IF and any logical IF there).
  void check_terminal(const Token& t, s::string_view stmt) const {
    if (ends_do_loop())
      error(t, s::string(stmt) + " statement cannot terminate a DO loop");
  }
  void add_statement(s::unique_ptr<ASTNode> node, const Token& start) {
    node->line = start.lno + 1;
    current_body().stmts.push_back(node.get());
    node.release();
    end_do_loops(start);
  }
  void end_do_loops(const Token& t);
  void close_construct();
  s::string describe(const Construct& c) const {
    const char* what = c.kind == CK::IF ? "the IF block"
                     : c.kind == CK::DO ? "the DO loop" : "the DO WHILE loop";
    return s::string(what) + " at " + where(c.at->lno + 1);
  }
  void check_unclosed(const Token& end) const;
  Expr parse_condition();
  void check_logical(
      const Expr& cond,
      const Token& at,
      s::string_view stmt) const
  {
    TY type = cond.type.type;
    if (type != TY::LOGICAL and type != TY::UNKNOWN)
      error(at, s::string(stmt) + " condition must be LOGICAL, not " +
            type_text(cond.type));
  }
  void parse_if();
  s::unique_ptr<ASTNode> parse_arith_if(Expr cond, const Token& start);
  void parse_else_if();
  void parse_else();
  void parse_end_if();
  void append_continue(CmpStmt& body, const Token& start);
  void parse_do();
  void parse_do_while();
  void open_loop(
      s::unique_ptr<ASTNode> loop,
      CmpStmt& body,
      const Token& at,
      s::string_view var,
      int terminal);
  void parse_end_do();
  s::unique_ptr<ASTNode> parse_goto();
  s::unique_ptr<ASTNode> parse_assign();
  s::unique_ptr<ASTNode> parse_entry();
  s::unique_ptr<ASTNode> parse_call();
  s::unique_ptr<ASTNode> parse_return();
  s::unique_ptr<ASTNode> parse_stop();
  s::unique_ptr<ASTNode> parse_continue() {
    ++mPos;
    return s::make_unique<Continue>(mLabel);
  }

  // array constructors (parser_constructor.cpp)
  Expr parse_constructor();
  [[noreturn]] void empty_constructor(const Token& open) const;
  bool at_constructor_end(bool slashes) const;
  bool constructor_type_ahead() const;
  void parse_constructor_type(ArrayConstructor& node);
  s::size_t parse_constructor_kind();
  bool keyword_ahead(s::string_view name) const;
  void parse_constructor_length(ArrayConstructor& node);
  s::unique_ptr<ASTNode> parse_constructor_item();
  void check_loop_var(const Token& var, s::size_t first);
  void check_constructor_items(
      const ArrayConstructor& node,
      const Token& at) const;

  // I/O statements and FORMAT (parser_io.cpp)
  s::unique_ptr<ASTNode> parse_io_statement();
  s::unique_ptr<ASTNode> parse_format_stmt();
  void parse_control_list(IoStmt& node, IOK stmt);
  void parse_spec(IoStmt& node, IOK stmt, IOS kind, const Token& at);
  s::unique_ptr<ASTNode> parse_unit(IOK stmt);
  void parse_format_id(IoStmt& node);
  void check_control_list(const IoStmt& node, IOK stmt, const Token& at);
  void check_open_close(const IoStmt& node, IOK stmt, const Token& at);
  s::optional<s::string> spec_text(const IoStmt& node, IOS kind) const;
  s::optional<s::string> const_chars(const ASTNode* node) const;
  const s::optional<s::string>& param_chars(const Param& param) const;
  void parse_io_list(IoStmt& node, bool input);
  bool implied_do_ahead() const;
  s::unique_ptr<ASTNode> parse_input_item();
  s::unique_ptr<ASTNode> parse_output_item();
  void check_variable(
      const ASTNode* node,
      const Token& at,
      s::string_view what,
      bool scalar) const;
  bool assumed_size(s::string_view name) const;
  void check_not_do_var(
      s::string_view name,
      const Token& at,
      s::string_view what) const
  {
    if (not mUnit.do_vars.empty() and
        mUnit.do_vars.contains(SymbolTable::key(name)))
      error(at, "DO variable '" + s::string(name) + "' cannot be redefined "
            "by " + s::string(what) + " inside its loop");
  }

  Expr parse_expr();
  void push_operator(const Token* start, Expr left, int level);
  Expr apply_operator(Expr right);
  FunType logical_operands(
      const Token& op_tok,
      BOP op,
      const Expr& left,
      const Expr& right) const;
  void check_comparison(
      const Token& op_tok,
      BOP op,
      const Expr& left,
      const Expr& right) const;
  void check_operands(
      const Token& op_tok,
      const Expr& left,
      const Expr& right,
      bool concat = false) const;
  void check_sign(const Token& sign, const Expr& operand) const;
  Expr parse_primary();
  [[noreturn]] void no_operand() const;
  Expr parse_literal(bool negative = false);
  s::optional<s::size_t> literal_kind(
      const Token& at,
      s::string_view text) const;
  s::size_t integer_literal_kind(
      const Token& at,
      s::string_view text,
      bool negative) const;
  void check_integer_part(const Token& at, s::string_view part) const;
  FunType real_literal_type(const Token& at, s::string_view text) const;
  bool skip_char_kind();
  Expr parse_name_ref();
  Expr bare_name(const Token& name);
  NameInfo check_name_ref(const Token& name);
  // gfortran: "Unexpected use of subroutine name 'f' at (1)"
  void check_not_subroutine(const Token& name, const NameInfo& info) const {
    if (info.subroutine)
      error(name, "'" + s::string(name.value) +
            "' is a subroutine and cannot be used in an expression");
  }
  Expr parse_function_ref(const Token& name, const NameInfo& info);
  s::optional<s::reference_wrapper<const IntrinsicInfo>> check_function(
      const Token& name,
      const NameInfo& info);
  Expr function_ref(
      const Token& name,
      NameInfo info,
      s::optional<s::reference_wrapper<const IntrinsicInfo>> intrinsic,
      s::vector<Expr> args);
  Expr parse_array_element(
      s::string_view name,
      FunType type,
      bool constant);
  Expr parse_subscript();
  // unchecked: retype_equivalenced checks the bounds, when the target's
  // type is final
  Expr parse_substring(Expr target, bool unchecked = false);
  void check_index(
      const Expr& index,
      const Token& open,
      const char* which) const;
  Expr make_substring(
      const Token& open,
      Expr target,
      Expr first,
      Expr last,
      bool unchecked) const;
  // the values of a substring's bounds as far as they are known
  struct SubstringBounds {
    s::optional<long long> first;
    s::optional<long long> last;
  };
  SubstringBounds check_substring(
      const Substring& sub,
      FunType whole,
      const Token& at,
      bool equivalence) const;
  s::vector<Expr> parse_arg_list(const Token& name, const ArgRules& rules);
  void place_mask(
      s::vector<Expr>& args,
      s::size_t positional,
      s::span<const DummyInfo> dummies);
  s::size_t begin_keyword_arg(
      const Token& name,
      s::vector<Expr>& args,
      s::span<const DummyInfo> dummies);
  void check_extreme_keywords(
      const Token& name,
      s::size_t positional,
      const s::vector<const Token*>& keywords) const;
  Expr parse_alternate_return(bool allowed);
  void check_stmt_func_args(
      const Token& name,
      const s::vector<Expr>& args) const;
  bool declared_differs(
      const Token& name,
      const NameInfo& info,
      const IntrinsicInfo& in,
      FunType own,
      const s::vector<Expr>& args) const;
  FunType call_type(
      const Token& name,
      const NameInfo& info,
      s::optional<s::reference_wrapper<const IntrinsicInfo>> intrinsic,
      const s::vector<Expr>& args) const;
  void check_intrinsic_args(
      const Token& name,
      const IntrinsicInfo& in,
      const s::vector<Expr>& args,
      s::size_t typed) const;
  bool known_scalar(const ASTNode* node) const;
  void check_no_section(
      const ASTNode* node,
      const Token& at,
      s::string_view what) const;
  FunType kind_result(
      const Token& name,
      const Expr& kind,
      TY type,
      FunType result) const;

private:
  const s::vector<Token>& mTokens;
  const SourceMap* mMap;  // nullptr: no included lines
  SymbolTable* mSymbols;  // table of the unit being parsed
  UnitState mUnit;
  // interactive session: its main program, its other units and the state
  // of the main program between blocks
  s::unique_ptr<Prog> mSession;
  s::unique_ptr<TransUnit> mSessionUnits;
  UnitState mSessionState;
  // what discard_block restores: the session before the last block; a block
  // of units has no state here
  s::optional<SessionBefore> mBefore;
  s::size_t mUnitsBefore = 0;
  // dummy arguments of the statement function whose body is being parsed;
  // they shadow the unit's names there
  s::vector<s::string_view> mStmtArgs;
  // index of the matching RPAREN of each LPAREN in the I/O list being
  // parsed, by token index minus mMatchBase (implied DO detection)
  s::vector<s::size_t> mMatch;
  // the variables of the implied DOs in the array constructor being parsed
  // that a loop around them must not have
  s::vector<s::string_view> mLoopVars;
  // the operators of the nested expressions being parsed, innermost last
  s::vector<Pending> mPending;
  s::vector<GlobalRef> mGlobalRefs;  // checked when the file is parsed
  s::vector<GlobalName> mGlobalNames;  // in source order, as mGlobalRefs
  // folded values of CHARACTER PARAMETERs (const_chars)
  mutable umap<const Param*, s::optional<s::string>> mParamChars;
  mutable BoundCache mBounds;  // of the unit being parsed
  // the constant operations and references folded by check_constants, empty
  // outside it
  mutable umap<const ASTNode*, Folded> mFolded;
  // the stacks of check_constants, kept to be reused
  mutable s::vector<Folded> mFoldValues;
  mutable s::vector<FoldTask> mFoldTasks;
  // the types kind_free_int tries for the UNKNOWN nodes of an expression,
  // empty outside it
  mutable umap<const ASTNode*, FunType> mTriedTypes;
  // the bound past MAX_BOUND_CHAIN levels that bound_value did not fold
  mutable const ASTNode* mBoundCut = nullptr;
  mutable const ASTNode* mBoundUser = nullptr;  // the bound being folded
  s::string_view mStmtName;
  s::size_t mMatchBase;
  // parse_expr nesting: the outermost expression of an executable
  // statement is checked once, as a whole (check_constants)
  s::size_t mExprDepth = 0;
  s::size_t mPos;
  s::size_t mEnd;         // index of the NEWLINE / EOF ending the statement
  // data_runs / check_data_bounds steps left for the current DATA list;
  // when spent, the checks are left to the interpreter
  long long mDataBudget;
  // first token of the last non-constant CHARACTER*(expr) length that
  // parse_length accepted, 0 for none: each entity of the type statement
  // parses its own copy (reparse_length)
  s::size_t mLengthAt = 0;
  Token mEof;
  int mLabel;             // label of the current statement
  mutable int mBoundChain = 0;  // levels of the bounds being folded
  // the vector subscripts of the DATA list being checked: the smallest and
  // the largest value, and their number
  mutable umap<const ASTNode*, DataSubscripts> mDataVectors;
  // where a constant must be, for errors in one with arrays; else nullptr
  mutable const Token* mConstantAt = nullptr;
  mutable bool mAnyKind = false;  // kind_free_int found a value
  int mNesting = 0;       // NestingGuard levels and exponents open
  int mOpenConstructors = 0;
  int mSlashLists = 0;    // those with (/ ... /), ended by a '/' before a ')'
  // the largest Expr::depth of the items of the array constructor so far
  int mItemDepth = 0;
  // whole arrays, sections, array constructors and references to functions that
  // may be arrays so far; also names that a later statement may make an array
  s::size_t mArrays = 0;
  // of these the array constructors and uses of PARAMETER arrays or their
  // sections
  s::size_t mConstantArrays = 0;
  bool mInterface;        // parsing the bodies of an INTERFACE block
  // interactive session: mBounds is good for the next block; a failed block
  // may have freed the nodes that are its keys
  bool mBoundsKept = false;
  // parsing an executable statement: names need a type under IMPLICIT
  // NONE (check_typed)
  bool mExecStmt = false;
  bool mParamValue = false;  // parsing the value of a PARAMETER
  BareArg mBareArg;  // the argument being parsed, if it is a bare name
};

} // namespace f77i

#endif // F77INTERPRET_PARSER_PARSER_H
