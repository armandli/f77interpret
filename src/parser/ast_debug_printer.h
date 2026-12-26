#ifndef F77INTERPRET_PARSER_AST_DEBUG_PRINTER_H
#define F77INTERPRET_PARSER_AST_DEBUG_PRINTER_H

#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include <alias.h>
#include <ast.h>

namespace f77i {

// Prints a tree with an explicit stack of tasks, not recursion: a deep tree
// (20000 nested loops, a sum of 100000 terms) would overflow the call
// stack. Each print_X prints the first line of its node and returns the
// tasks that print the rest, in order.
struct ASTPrinter {
  s::ostream& print(s::ostream& out, const ASTNode* root) const;
  s::ostream& print(s::ostream& out, const CmpStmt& stmt) const;

protected:
  // kind of printing task: a node (nullptr prints <null>), a CmpStmt, or a
  // line of text
  enum class PK : int { NODE, BLOCK, LINE };
  struct Task {
    s::string text;
    const ASTNode* node;
    const CmpStmt* block;
    int depth;
    PK kind;
  };
  using Tasks = s::vector<Task>;

  static Task node_task(const ASTNode* node, int depth) {
    return Task{{}, node, nullptr, depth, PK::NODE};
  }
  static Task block_task(const CmpStmt& block, int depth) {
    return Task{{}, nullptr, &block, depth, PK::BLOCK};
  }
  static Task line_task(s::string text, int depth) {
    return Task{s::move(text), nullptr, nullptr, depth, PK::LINE};
  }

  s::ostream& run(s::ostream& out, Task first) const;
  s::ostream& indent(s::ostream& out, int depth) const;
  Tasks print_node(s::ostream& out, const ASTNode* node, int depth) const;
  Tasks print_cmpstmt(s::ostream& out, const CmpStmt& stmt, int depth) const;

  Tasks print_sub(s::ostream& out, const Sub& node, int depth) const;
  Tasks print_prog(s::ostream& out, const Prog& node, int depth) const;
  Tasks print_if(s::ostream& out, const If& node, int depth) const;
  Tasks print_do(s::ostream& out, const Do& node, int depth) const;
  Tasks print_function(s::ostream& out, const Function& node, int depth) const;
  Tasks print_assign(s::ostream& out, const Assign& node, int depth) const;
  Tasks print_binaryop(s::ostream& out, const BinaryOp& node, int depth) const;
  Tasks print_unaryop(s::ostream& out, const UnaryOp& node, int depth) const;
  Tasks print_var(s::ostream& out, const Var& node, int depth) const;
  Tasks print_star(s::ostream& out, const Star& node, int depth) const;
  Tasks print_implicit(s::ostream& out, const Implicit& node, int depth) const;
  Tasks print_goto(s::ostream& out, const Goto& node, int depth) const;
  Tasks print_format(s::ostream& out, const Format& node, int depth) const;
  Tasks print_data(s::ostream& out, const Data& node, int depth) const;
  Tasks print_common(s::ostream& out, const Common& node, int depth) const;
  Tasks print_external(s::ostream& out, const External& node, int depth) const;
  Tasks print_dimension(
      s::ostream& out,
      const Dimension& node,
      int depth) const;
  Tasks print_stop(s::ostream& out, const Stop& node, int depth) const;
  Tasks print_pause(s::ostream& out, const Pause& node, int depth) const;
  Tasks print_entry(s::ostream& out, const Entry& node, int depth) const;
  Tasks print_interface(
      s::ostream& out,
      const Interface& node,
      int depth) const;
  Tasks print_equivalence(
      s::ostream& out,
      const Equivalence& node,
      int depth) const;
  Tasks print_intrinsic(
      s::ostream& out,
      const Intrinsic& node,
      int depth) const;
  Tasks print_param(s::ostream& out, const Param& node, int depth) const;
  Tasks print_save(s::ostream& out, const Save& node, int depth) const;
  Tasks print_io(s::ostream& out, const IoStmt& node, int depth) const;
  Tasks print_continue(s::ostream& out, const Continue& node, int depth) const;
  Tasks print_return(s::ostream& out, const Return& node, int depth) const;
  Tasks print_call(s::ostream& out, const Call& node, int depth) const;
  Tasks print_lit(s::ostream& out, const Lit& node, int depth) const;
  Tasks print_indexing(s::ostream& out, const Indexing& node, int depth) const;
  Tasks print_triplet(s::ostream& out, const Triplet& node, int depth) const;
  Tasks print_constructor(
      s::ostream& out,
      const ArrayConstructor& node,
      int depth) const;
  Tasks print_decl(s::ostream& out, const Decl& node, int depth) const;
  Tasks print_indexlist(
      s::ostream& out,
      const IndexList& node,
      int depth) const;
  Tasks print_transunit(
      s::ostream& out,
      const TransUnit& node,
      int depth) const;
  Tasks print_blockdata(
      s::ostream& out,
      const BlockData& node,
      int depth) const;
  Tasks print_substring(
      s::ostream& out,
      const Substring& node,
      int depth) const;
  Tasks print_stmtfunc(s::ostream& out, const StmtFunc& node, int depth) const;
  Tasks print_bound(s::ostream& out, const Bound& node, int depth) const;
  Tasks print_implied_do(
      s::ostream& out,
      const ImpliedDo& node,
      int depth) const;
  Tasks print_repeat(
      s::ostream& out,
      const Repeat& node,
      int depth) const;
  s::ostream& print_loop_labels(
      s::ostream& out,
      int terminal,
      int label) const;
  Tasks print_do_while(
      s::ostream& out,
      const DoWhile& node,
      int depth) const;
  Tasks print_computed_goto(
      s::ostream& out,
      const ComputedGoto& node,
      int depth) const;
  Tasks print_arith_if(
      s::ostream& out,
      const ArithIf& node,
      int depth) const;
  Tasks print_assign_label(
      s::ostream& out,
      const AssignLabel& node,
      int depth) const;
  Tasks print_alt_return(
      s::ostream& out,
      const AltReturn& node,
      int depth) const
  {
    indent(out, depth) << "AltReturn { target=" << node.target << " }\n";
    return {};
  }
  s::ostream& print_type(s::ostream& out, FunType type) const;
  s::ostream& print_params(
      s::ostream& out,
      const s::vector<s::string_view>& params) const;

  const char* ty_name(TY ty) const;
  const char* io_name(const IoStmt& node) const;
  const char* ios_name(IOS kind) const;
  const char* bop_name(BOP op) const;
  const char* uop_name(UOP op) const;
};

} // namespace f77i

#endif // F77INTERPRET_PARSER_AST_DEBUG_PRINTER_H
