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
  // variable.
  enum class DK : int { BOUND_VAR, ASSUMED_LENGTH, SAVED_BLOCK };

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

  // Parse state of the program unit being parsed.
  struct UnitState {
    s::vector<Deferred> deferred;
    // PARAMETERs typed implicitly, which a later IMPLICIT must not retype
    s::vector<s::string_view> implicit_params;
    uset<s::string> common_blocks;  // SymbolTable keys; "" is blank common
    s::string_view function;        // result variable of a FUNCTION
    // DATA check steps left for the whole unit: bounds the cost of many
    // large DATA statements; past it their checks are left to the
    // interpreter
    long long data_steps = 500000;
    s::uint32_t implicit_letters = 0;  // bit i: letter 'A' + i was given a type
    bool subprogram = false;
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
  int parse_label(const Token& t) const;
  StmtKind classify() const;

  void begin_unit(
      SymbolTable& table,
      const s::vector<s::string_view>& dummies,
      s::string_view function,
      bool subprogram);
  void finish_unit();
  s::unique_ptr<ASTNode> parse_unit();
  s::unique_ptr<ASTNode> parse_program();
  s::unique_ptr<ASTNode> parse_subroutine();
  s::unique_ptr<ASTNode> parse_function();
  s::unique_ptr<ASTNode> parse_block_data();
  s::unique_ptr<ASTNode> parse_implicit_main();
  void parse_body(CmpStmt& body, bool header);
  s::vector<s::string_view> parse_dummy_args();
  bool is_function_header() const;
  s::size_t type_keyword_end(s::size_t i) const;

  NameInfo resolve(s::string_view name) const;
  s::optional<s::reference_wrapper<const IntrinsicInfo>> intrinsic_of(
      s::string_view name,
      const NameInfo& info) const;
  bool is_stmt_arg(s::string_view name) const;

  void parse_statement(CmpStmt& body);
  s::unique_ptr<ASTNode> parse_keyword_statement();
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
  s::unique_ptr<ASTNode> parse_implied_do(
      s::unique_ptr<ASTNode> (Parser::*item)());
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
  s::unique_ptr<ASTNode> parse_call();
  s::unique_ptr<ASTNode> parse_return();
  s::unique_ptr<ASTNode> parse_stop();
  s::unique_ptr<ASTNode> parse_continue() {
    ++mPos;
    return s::make_unique<Continue>(mLabel);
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
  s::vector<Expr> parse_arg_list();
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
  s::string_view mStmtName;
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
