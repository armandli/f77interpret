#ifndef F77INTERPRET_TEST_PARSER_FIXTURE_H
#define F77INTERPRET_TEST_PARSER_FIXTURE_H

#include <chrono>
#include <functional>
#include <initializer_list>
#include <list>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ast.h>
#include <exception.h>
#include <lexer.h>
#include <parser.h>

namespace f77i {

namespace parser_test {

// Joins code lines into fixed-form source: each line gets the 6-column
// prefix unless it already starts with a label field (5 chars + blank).
inline std::string source(std::initializer_list<std::string> lines) {
  std::string out;
  for (const std::string& line : lines) {
    if (line.size() >= 6 and line[5] == ' ' and
        line.find_first_not_of(" 0123456789") >= 5)
      out += line + "\n";
    else
      out += "      " + line + "\n";
  }
  return out;
}

// Compact prefix notation of an expression tree for table-driven checks.
inline std::string sexpr(const ASTNode* node) {
  if (node == nullptr) return "_";
  if (auto* n = dynamic_cast<const Lit*>(node)) return std::string(n->value);
  if (auto* n = dynamic_cast<const Var*>(node)) return std::string(n->name);
  if (auto* n = dynamic_cast<const UnaryOp*>(node)) {
    const char* op = n->op == UOP::NEG ? "neg" : n->op == UOP::POS ? "pos"
                                                                   : "not";
    return std::string("(") + op + " " + sexpr(n->expr) + ")";
  }
  if (auto* n = dynamic_cast<const BinaryOp*>(node)) {
    static const char* names[] = {
      "+", "-", "*", "/", "**", "eq", "ne", "gt", "ge", "lt", "le", "and",
      "or", "not", "eqv", "neqv", "//", "?",
    };
    return std::string("(") + names[static_cast<int>(n->op)] + " " +
           sexpr(n->left) + " " + sexpr(n->right) + ")";
  }
  if (auto* n = dynamic_cast<const Call*>(node)) {
    std::string out = std::string(n->name) + "(";
    for (std::size_t i = 0; i < n->arguments.size(); ++i)
      out += (i ? "," : "") + sexpr(n->arguments[i]);
    return out + ")";
  }
  if (auto* n = dynamic_cast<const Indexing*>(node)) {
    std::string out = sexpr(n->variable) + "[";
    for (std::size_t i = 0; i < n->indexes->indexes.size(); ++i)
      out += (i ? "," : "") + sexpr(n->indexes->indexes[i]);
    return out + "]";
  }
  if (auto* n = dynamic_cast<const Substring*>(node))
    return sexpr(n->target) + "{" + sexpr(n->first) + ":" + sexpr(n->last) +
           "}";
  if (dynamic_cast<const Star*>(node) != nullptr) return "*";
  if (auto* n = dynamic_cast<const Bound*>(node))
    return n->lower == nullptr ? sexpr(n->upper)
                               : sexpr(n->lower) + ":" + sexpr(n->upper);
  if (auto* n = dynamic_cast<const Repeat*>(node))
    return sexpr(n->count) + "*" + sexpr(n->value);
  if (auto* n = dynamic_cast<const ImpliedDo*>(node)) {
    std::string out = "(";
    for (const ASTNode* item : n->items)
      out += sexpr(item) + ",";
    out += sexpr(n->variable) + "=" + sexpr(n->first) + "," + sexpr(n->last);
    if (n->step != nullptr) out += "," + sexpr(n->step);
    return out + ")";
  }
  return "<?>";
}

inline FunType expr_type(const ASTNode* node) {
  if (auto* n = dynamic_cast<const Lit*>(node)) return n->type;
  if (auto* n = dynamic_cast<const Var*>(node)) return n->rtype;
  if (auto* n = dynamic_cast<const UnaryOp*>(node)) return n->rtype;
  if (auto* n = dynamic_cast<const BinaryOp*>(node)) return n->rtype;
  if (auto* n = dynamic_cast<const Call*>(node)) return n->rtype;
  if (auto* n = dynamic_cast<const Indexing*>(node)) return n->rtype;
  if (auto* n = dynamic_cast<const Substring*>(node)) return n->rtype;
  return FunType(TY::VOID);
}

} // namespace parser_test

struct ParserTest : ::testing::Test {
protected:
  // The source text must outlive the tree: token values view into it, or
  // into the lexer's texts (continued and padded constants).
  std::unique_ptr<TransUnit> parse(std::string text) {
    mSource = std::move(text);
    Lexer lexer(mConfig);
    mTokens = lexer.tokenize(mSource);
    lexer.append_eof(mTokens);
    mTexts = lexer.take_texts();
    Parser parser(mTokens);
    return parser.parse();
  }

  // Parses "decls; X = expr; END" and returns the assigned expression; X
  // is declared target first unless it is REAL, its implicit type (an
  // assignment converts only to a fitting type: LOGICAL, CHARACTER*64).
  const ASTNode* parse_expr(const std::string& expr,
                            std::initializer_list<std::string> decls = {},
                            const std::string& target = "REAL") {
    std::string text;
    if (target != "REAL") text += "      " + target + " X\n";
    for (const std::string& d : decls) text += "      " + d + "\n";
    text += "      X = " + expr + "\n      END\n";
    mTree = parse(text);
    const auto* prog = dynamic_cast<const Prog*>(mTree->units.at(0));
    const auto* assign =
        dynamic_cast<const Assign*>(prog->body.stmts.back());
    return assign->expr;
  }

  // syntax_error message of parsing text, or "" when it parses.
  std::string error_of(std::string text) {
    try {
      parse(std::move(text));
    } catch (const syntax_error& e) {
      return e.what();
    }
    return "";
  }

  // Parsing make(4 * n) must take less than 8 times as long as make(n):
  // about 4 times for linear or n log n work, 16 for quadratic. A ratio,
  // unlike a wall-clock limit, holds under machine load, which slows both
  // sizes alike; each size is timed as the best of two runs, a load burst
  // that still skews one attempt is retried (super-linear work fails every
  // attempt), and the slack covers timer resolution. mTree is left holding
  // make(4 * n).
  void expect_linear_parse(
      const std::function<std::string(int)>& make,
      int n)
  {
    std::string small = make(n);
    std::string large = make(4 * n);
    double one = 0.0;
    double four = 0.0;
    for (int attempt = 0; attempt < 3; ++attempt) {
      one = best_parse_seconds(small);
      four = best_parse_seconds(large);
      if (four < 8.0 * one + 0.01) return;
    }
    ADD_FAILURE() << "parse time not linear: n = " << n << ": " << one
                  << " s, 4n: " << four << " s";
  }

  double best_parse_seconds(const std::string& text) {
    double best = 0.0;
    for (int run = 0; run < 2; ++run) {
      auto start = std::chrono::steady_clock::now();
      mTree = parse(text);
      std::chrono::duration<double> elapsed =
          std::chrono::steady_clock::now() - start;
      if (run == 0 or elapsed.count() < best) best = elapsed.count();
    }
    return best;
  }

  const CmpStmt& body(const TransUnit& tu, std::size_t unit = 0) {
    const ASTNode* u = tu.units.at(unit);
    if (auto* p = dynamic_cast<const Prog*>(u)) return p->body;
    if (auto* p = dynamic_cast<const Sub*>(u)) return p->body;
    if (auto* p = dynamic_cast<const Function*>(u)) return p->body;
    return dynamic_cast<const BlockData*>(u)->body;
  }

  Config mConfig;
  std::string mSource;
  std::vector<Token> mTokens;
  std::list<std::string> mTexts;
  std::unique_ptr<TransUnit> mTree;
};

} // namespace f77i

#endif // F77INTERPRET_TEST_PARSER_FIXTURE_H
