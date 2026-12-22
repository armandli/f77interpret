#ifndef F77INTERPRET_PARSER_PARSER_H
#define F77INTERPRET_PARSER_PARSER_H

#include <cstddef>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <alias.h>
#include <ast.h>
#include <exception.h>
#include <symbol_table.h>
#include <token.h>

namespace f77i {

// An expression subtree together with its F77 result type.
struct Expr {
  s::unique_ptr<ASTNode> node;
  FunType type;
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

  // What one symbol table lookup tells about a name.
  struct NameInfo {
    FunType type;
    bool is_array;
    bool typed;
    bool stmt_func;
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

  s::unique_ptr<ASTNode> parse_unit();
  s::unique_ptr<ASTNode> parse_program();
  s::unique_ptr<ASTNode> parse_subroutine();
  s::unique_ptr<ASTNode> parse_function();
  s::unique_ptr<ASTNode> parse_block_data();
  s::unique_ptr<ASTNode> parse_implicit_main();
  void parse_body(CmpStmt& body, bool header);
  s::vector<s::string_view> parse_dummy_args();
  bool is_function_header() const;

  NameInfo resolve(s::string_view name) const;

  void parse_statement(CmpStmt& body);
  s::unique_ptr<ASTNode> parse_keyword_statement();
  s::unique_ptr<ASTNode> parse_assignment();
  s::unique_ptr<ASTNode> parse_stmt_func(s::string_view name, FunType type);
  void parse_type_decl(CmpStmt& body);
  FunType parse_type_spec();
  FunType parse_length(TY type);
  s::unique_ptr<IndexList> parse_dim_list();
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
  s::vector<s::unique_ptr<ASTNode>> parse_arg_list();

private:
  const s::vector<Token>& mTokens;
  SymbolTable* mSymbols;  // table of the unit being parsed
  s::size_t mPos;
  s::size_t mEnd;         // index of the NEWLINE / EOF ending the statement
  Token mEof;
  int mLabel;             // label of the current statement
  bool mExecutable;       // an executable statement was seen in this unit
};

} // namespace f77i

#endif // F77INTERPRET_PARSER_PARSER_H
