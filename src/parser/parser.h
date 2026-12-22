#ifndef F77INTERPRET_PARSER_PARSER_H
#define F77INTERPRET_PARSER_PARSER_H

#include <cstddef>
#include <cstdint>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <alias.h>
#include <ast.h>
#include <exception.h>
#include <symbol_table.h>
#include <token.h>
#include <typing.h>

namespace f77i {

// An expression subtree together with its F77 result type.
struct Expr {
  s::unique_ptr<ASTNode> node;
  FunType type;
};

// Implied-DO variables in scope while checking a DATA item, with their
// current values when known.
using ConstEnv = s::vector<s::pair<s::string_view, s::optional<long long>>>;

// count consecutive DATA values or variables of one type
struct DataRun {
  long long count;
  TY type;
  bool hollerith;  // a Hollerith value initializes any type
};

// Recursive-descent parser over the lexer's token vector. A statement is the
// token run up to the next NEWLINE. The first error throws
// syntax_error("line N: ...") with N the 1-based physical line; there is no
// recovery. The returned tree holds string_views into the token values, so
// the source buffer the tokens point into must outlive it.
struct Parser {
  explicit Parser(const s::vector<Token>& tokens);
  // the parser keeps a reference to the tokens: a temporary would dangle
  explicit Parser(s::vector<Token>&&) = delete;

  s::unique_ptr<TransUnit> parse();

protected:
  enum class StmtKind : int { ASSIGNMENT, DO_LOOP, KEYWORD };
  // Checks run at END, when every specification statement of the unit is
  // known: a COMMON statement may follow the array bound that uses its
  // variable; an ASSIGN may follow the assigned GO TO using its variable.
  enum class DK : int {
    BOUND_VAR, ASSUMED_LENGTH, SAVED_BLOCK, ASSIGNED_GOTO, ASSIGNED_FORMAT
  };
  // kind of program unit
  enum class UK : int { MAIN, SUBROUTINE, FUNCTION, BLOCK_DATA };
  // kind of open construct
  enum class CK : int { IF, DO, DO_WHILE };
  // kind of I/O statement
  enum class IOK : int {
    READ, WRITE, PRINT, OPEN, CLOSE, INQUIRE, REWIND, BACKSPACE, ENDFILE
  };

  // What one symbol table lookup tells about a name.
  struct NameInfo {
    FunType type;
    bool is_array;
    bool stmt_func;
    bool param;      // PARAMETER constant
    bool procedure;  // named in an EXTERNAL or INTRINSIC statement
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
    CK kind;
  };

  struct PendingEntry {
    const Token* at;
    Entry* node;
  };

  // Parse state of the program unit being parsed.
  struct UnitState {
    s::vector<Deferred> deferred;
    // open constructs, innermost last; body is the unit's body
    s::vector<Construct> constructs;
    s::vector<PendingEntry> entries;  // checked and typed at END
    // PARAMETERs typed implicitly, which a later IMPLICIT must not retype
    s::vector<s::string_view> implicit_params;
    uset<s::string> common_blocks;  // SymbolTable keys; "" is blank common
    uset<s::string> entry_names;    // SymbolTable keys of ENTRY names
    uset<s::string> assigned;       // SymbolTable keys of ASSIGN targets
    uset<s::string> do_vars;        // SymbolTable keys of active DO variables
    umap<int, int> do_terminals;    // open labelled DO loops per terminal
    s::string_view name;            // name of the unit, empty for main
    s::string_view function;        // result variable of a FUNCTION
    CmpStmt* body = nullptr;
    // DATA check steps left for the whole unit: bounds the cost of many
    // large DATA statements; past it their checks are left to the
    // interpreter
    long long data_steps = 500000;
    s::uint32_t implicit_letters = 0;  // bit i: letter 'A' + i was given a type
    UK kind = UK::MAIN;
    bool executable = false;     // an executable statement was seen
    bool implicit_open = true;   // only IMPLICIT, PARAMETER, FORMAT so far
    bool implicit_none = false;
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
  bool group_has_colon(s::size_t lparen) const {
    int depth = 0;
    for (s::size_t i = lparen; i < mEnd; ++i) {
      TT type = tok(i).type;
      if (type == TT::LPAREN) ++depth;
      else if (type == TT::RPAREN and --depth == 0) return false;
      else if (type == TT::COLON and depth == 1) return true;
    }
    return false;
  }
  bool has_top_level(TT type, s::size_t from) const {
    int depth = 0;
    for (s::size_t i = from; i < mEnd; ++i) {
      TT t = tok(i).type;
      if (t == TT::LPAREN) ++depth;
      else if (t == TT::RPAREN) --depth;
      else if (t == type and depth == 0) return true;
    }
    return false;
  }
  [[noreturn]] void error(const Token& t, s::string_view msg) const {
    throw syntax_error(
        "line " + s::to_string(t.lno + 1) + ": " + s::string(msg));
  }
  [[noreturn]] void unexpected(const Token& t) const {
    if (t.type == TT::NEWLINE) error(t, "unexpected end of statement");
    if (t.type == TT::END_OF_FILE) error(t, "unexpected end of file");
    error(t, "unexpected '" + s::string(t.value) + "'");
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
  // A statement label in a statement (GO TO 10, DO 10, CALL S(*10)).
  int parse_label_ref() {
    if (not at(TT::INT_LITERAL))
      error(peek(), "expected a statement label, found " +
            (mPos < mEnd ? "'" + s::string(peek().value) + "'"
                         : s::string("end of statement")));
    return parse_label(tok(mPos++));
  }
  s::vector<int> parse_label_list();
  StmtKind classify() const;

  bool subprogram() const {
    return mUnit.kind == UK::SUBROUTINE or mUnit.kind == UK::FUNCTION;
  }
  void begin_unit(
      SymbolTable& table,
      const s::vector<s::string_view>& dummies,
      s::string_view function,
      UK kind);
  void finish_unit();
  void finish_entries();
  s::unique_ptr<ASTNode> parse_unit();
  s::unique_ptr<ASTNode> parse_program();
  s::unique_ptr<ASTNode> parse_subroutine();
  s::unique_ptr<ASTNode> parse_function();
  s::unique_ptr<ASTNode> parse_block_data();
  s::unique_ptr<ASTNode> parse_implicit_main();
  void parse_body(CmpStmt& body, bool header);
  s::vector<s::string_view> parse_dummy_args(bool alt_returns);
  bool is_function_header() const;
  s::size_t type_keyword_end(s::size_t i) const;

  NameInfo resolve(s::string_view name) const;
  s::optional<s::reference_wrapper<const IntrinsicInfo>> intrinsic_of(
      s::string_view name,
      const NameInfo& info) const;
  bool is_stmt_arg(s::string_view name) const;

  void parse_statement();
  s::unique_ptr<ASTNode> parse_keyword_statement();
  s::unique_ptr<ASTNode> parse_consequent();
  s::unique_ptr<ASTNode> parse_assignment();
  s::unique_ptr<ASTNode> parse_stmt_func(s::string_view name, FunType type);

  // specification statements (parser_spec.cpp)
  bool parse_specification(CmpStmt& body);
  void parse_type_decl(CmpStmt& body);
  FunType parse_type_spec();
  FunType parse_length(TY type);
  s::vector<s::unique_ptr<ASTNode>> parse_bounds(
      const Token& name,
      bool common);
  void check_bound(const ASTNode* bound, const Token& name, bool common);
  void set_dims(const Token& name, const s::vector<ASTNode*>& dims);
  void parse_dimension(CmpStmt& body);
  void parse_common(CmpStmt& body);
  void parse_parameter(CmpStmt& body);
  void parse_equivalence(CmpStmt& body);
  void parse_data(CmpStmt& body);
  void check_storage_name(const Token& name, s::string_view stmt) const;
  s::unique_ptr<ASTNode> parse_data_values(
      s::vector<s::unique_ptr<ASTNode>> variables,
      const Token& start,
      int label);
  s::unique_ptr<ASTNode> parse_data_object();
  s::unique_ptr<ASTNode> parse_data_constant();
  // io: an I/O list implied DO, whose variable may be REAL or DOUBLE
  // PRECISION and whose limits need not be constant
  s::unique_ptr<ASTNode> parse_implied_do(
      s::unique_ptr<ASTNode> (Parser::*item)(),
      bool io);
  Expr parse_designator(bool data);
  s::unique_ptr<ASTNode> parse_implicit();
  s::unique_ptr<ASTNode> parse_external();
  s::unique_ptr<ASTNode> parse_intrinsic();
  s::unique_ptr<ASTNode> parse_save();

  // constant expressions and DATA checks (parser_const.cpp)
  const ASTNode* non_constant(
      const ASTNode* node,
      const ConstEnv& env = {}) const;
  s::string non_constant_reason(const ASTNode* node) const;
  s::optional<long long> const_int(
      const ASTNode* node,
      const Token& at,
      const ConstEnv& env = {}) const;
  s::optional<double> const_real(const ASTNode* node, const Token& at) const;
  s::optional<long long> fold_intrinsic(
      const Call& call,
      const Token& at,
      const ConstEnv& env) const;
  s::optional<long long> array_size(const Symbol& sym, const Token& at) const;
  void check_data_item(
      const ASTNode* item,
      const ConstEnv& active,
      const Token& at) const;
  void check_data_element(
      const Indexing& element,
      const ConstEnv& env,
      const Token& at) const;
  void check_const_division(const ASTNode* node, const Token& at) const;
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
    current_body().stmts.push_back(node.get());
    node.release();
    end_do_loops(start);
  }
  void end_do_loops(const Token& t);
  void close_construct();
  s::string describe(const Construct& c) const {
    const char* what = c.kind == CK::IF ? "the IF block"
                     : c.kind == CK::DO ? "the DO loop" : "the DO WHILE loop";
    return s::string(what) + " at line " + s::to_string(c.at->lno + 1);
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
  Expr parse_or();
  Expr parse_and();
  Expr parse_not();
  Expr parse_relational();
  Expr parse_concat();
  Expr parse_additive();
  Expr parse_signed_term();
  Expr parse_term();
  Expr parse_operand_after_op();
  Expr parse_factor();
  Expr parse_primary();
  Expr parse_literal();
  Expr parse_name_ref();
  Expr parse_array_element(s::string_view name, FunType type);
  Expr parse_substring(Expr target);
  s::vector<Expr> parse_arg_list(bool alt_returns);
  FunType call_type(
      const Token& name,
      const NameInfo& info,
      s::optional<s::reference_wrapper<const IntrinsicInfo>> intrinsic,
      const s::vector<Expr>& args) const;

private:
  const s::vector<Token>& mTokens;
  SymbolTable* mSymbols;  // table of the unit being parsed
  UnitState mUnit;
  // dummy arguments of the statement function whose body is being parsed;
  // they shadow the unit's names there
  s::vector<s::string_view> mStmtArgs;
  // index of the matching RPAREN of each LPAREN in the I/O list being
  // parsed, by token index minus mMatchBase (implied DO detection)
  s::vector<s::size_t> mMatch;
  // folded values of CHARACTER PARAMETERs (const_chars)
  mutable umap<const Param*, s::optional<s::string>> mParamChars;
  s::string_view mStmtName;
  s::size_t mMatchBase;
  s::size_t mPos;
  s::size_t mEnd;         // index of the NEWLINE / EOF ending the statement
  // data_runs / check_data_bounds steps left for the current DATA list;
  // when spent, the checks are left to the interpreter
  long long mDataBudget;
  Token mEof;
  int mLabel;             // label of the current statement
  // the argument being parsed is a bare name (CALL S(F)): a procedure name
  // may stand there without an argument list
  bool mDirectArg;
};

} // namespace f77i

#endif // F77INTERPRET_PARSER_PARSER_H
