#include <ast_debug_printer.h>

#include <algorithm>
#include <string>
#include <string_view>

namespace f77i {

namespace {

constexpr int kIndentWidth = 2;
// Deeper lines are indented as at this depth and start with their depth
// in brackets ("[150] DoWhile"): fully indented, the output of a deep tree
// (20000 nested loops) would grow with the square of its depth.
constexpr int MAX_INDENT_DEPTH = 100;
constexpr s::string_view BLANKS =
    "                                                                ";

} // namespace

s::ostream& ASTPrinter::indent(s::ostream& out, int depth) const {
  s::size_t blanks =
      static_cast<s::size_t>(s::min(depth, MAX_INDENT_DEPTH) * kIndentWidth);
  while (blanks > 0) {
    s::size_t n = s::min(blanks, BLANKS.size());
    out.write(BLANKS.data(), static_cast<s::streamsize>(n));
    blanks -= n;
  }
  if (depth > MAX_INDENT_DEPTH) out << '[' << depth << "] ";
  return out;
}

// Prints the tasks depth first: a task's follow-ups go on the stack in
// reverse, so the first is printed next.
s::ostream& ASTPrinter::run(s::ostream& out, Task first) const {
  Tasks stack;
  stack.push_back(s::move(first));
  while (not stack.empty()) {
    Task task = s::move(stack.back());
    stack.pop_back();
    Tasks next;
    switch (task.kind) {
    case PK::NODE:
      next = print_node(out, task.node, task.depth);

    break; case PK::BLOCK:
      next = print_cmpstmt(out, *task.block, task.depth);

    break; default:
      indent(out, task.depth) << task.text << "\n";
    }
    for (s::size_t i = next.size(); i-- > 0;)
      stack.push_back(s::move(next[i]));
  }
  return out;
}

const char* ASTPrinter::ty_name(TY ty) const {
  switch (ty) {
    case TY::INTEGER:   return "INTEGER";
    case TY::REAL:      return "REAL";
    case TY::DOUBLE:    return "DOUBLE";
    case TY::COMPLEX:   return "COMPLEX";
    case TY::CHARACTER: return "CHARACTER";
    case TY::LOGICAL:   return "LOGICAL";
    case TY::VOID:      return "VOID";
    case TY::UNKNOWN:   return "UNKNOWN";
  }
  return "UNKNOWN";
}

const char* ASTPrinter::bop_name(BOP op) const {
  switch (op) {
    case BOP::ADD:  return "ADD";
    case BOP::SUB:  return "SUB";
    case BOP::MUL:  return "MUL";
    case BOP::DIV:  return "DIV";
    case BOP::POW:  return "POW";
    case BOP::EQ:   return "EQ";
    case BOP::NE:   return "NE";
    case BOP::GT:   return "GT";
    case BOP::GE:   return "GE";
    case BOP::LT:   return "LT";
    case BOP::LE:   return "LE";
    case BOP::AND:  return "AND";
    case BOP::OR:   return "OR";
    case BOP::NOT:  return "NOT";
    case BOP::EQV:  return "EQV";
    case BOP::NEQV: return "NEQV";
    case BOP::CAT:  return "CAT";
    case BOP::UNKNOWN: return "UNKNOWN";
  }
  return "UNKNOWN";
}

const char* ASTPrinter::uop_name(UOP op) const {
  switch (op) {
    case UOP::NEG:     return "NEG";
    case UOP::POS:     return "POS";
    case UOP::NOT:     return "NOT";
    case UOP::PAREN:   return "PAREN";
    case UOP::UNKNOWN: return "UNKNOWN";
  }
  return "UNKNOWN";
}

ASTPrinter::Tasks ASTPrinter::print_node(
    s::ostream& out,
    const ASTNode* node,
    int depth) const
{
  if (node == nullptr) {
    indent(out, depth) << "<null>\n";
    return {};
  }
  if (const auto* n = dynamic_cast<const TransUnit*>(node))
    return print_transunit(out, *n, depth);
  if (const auto* n = dynamic_cast<const BlockData*>(node))
    return print_blockdata(out, *n, depth);
  if (const auto* n = dynamic_cast<const Substring*>(node))
    return print_substring(out, *n, depth);
  if (const auto* n = dynamic_cast<const StmtFunc*>(node))
    return print_stmtfunc(out, *n, depth);
  if (const auto* n = dynamic_cast<const Bound*>(node))
    return print_bound(out, *n, depth);
  if (const auto* n = dynamic_cast<const ImpliedDo*>(node))
    return print_implied_do(out, *n, depth);
  if (const auto* n = dynamic_cast<const Repeat*>(node))
    return print_repeat(out, *n, depth);
  if (const auto* n = dynamic_cast<const Prog*>(node))
    return print_prog(out, *n, depth);
  if (const auto* n = dynamic_cast<const Sub*>(node))
    return print_sub(out, *n, depth);
  if (const auto* n = dynamic_cast<const Function*>(node))
    return print_function(out, *n, depth);
  if (const auto* n = dynamic_cast<const If*>(node))
    return print_if(out, *n, depth);
  if (const auto* n = dynamic_cast<const Do*>(node))
    return print_do(out, *n, depth);
  if (const auto* n = dynamic_cast<const DoWhile*>(node))
    return print_do_while(out, *n, depth);
  if (const auto* n = dynamic_cast<const ComputedGoto*>(node))
    return print_computed_goto(out, *n, depth);
  if (const auto* n = dynamic_cast<const ArithIf*>(node))
    return print_arith_if(out, *n, depth);
  if (const auto* n = dynamic_cast<const AssignLabel*>(node))
    return print_assign_label(out, *n, depth);
  if (const auto* n = dynamic_cast<const AltReturn*>(node))
    return print_alt_return(out, *n, depth);
  if (const auto* n = dynamic_cast<const Assign*>(node))
    return print_assign(out, *n, depth);
  if (const auto* n = dynamic_cast<const BinaryOp*>(node))
    return print_binaryop(out, *n, depth);
  if (const auto* n = dynamic_cast<const UnaryOp*>(node))
    return print_unaryop(out, *n, depth);
  if (const auto* n = dynamic_cast<const Var*>(node))
    return print_var(out, *n, depth);
  if (const auto* n = dynamic_cast<const Star*>(node))
    return print_star(out, *n, depth);
  if (const auto* n = dynamic_cast<const Implicit*>(node))
    return print_implicit(out, *n, depth);
  if (const auto* n = dynamic_cast<const Goto*>(node))
    return print_goto(out, *n, depth);
  if (const auto* n = dynamic_cast<const Format*>(node))
    return print_format(out, *n, depth);
  if (const auto* n = dynamic_cast<const Data*>(node))
    return print_data(out, *n, depth);
  if (const auto* n = dynamic_cast<const Common*>(node))
    return print_common(out, *n, depth);
  if (const auto* n = dynamic_cast<const External*>(node))
    return print_external(out, *n, depth);
  if (const auto* n = dynamic_cast<const Dimension*>(node))
    return print_dimension(out, *n, depth);
  if (const auto* n = dynamic_cast<const Stop*>(node))
    return print_stop(out, *n, depth);
  if (const auto* n = dynamic_cast<const Pause*>(node))
    return print_pause(out, *n, depth);
  if (const auto* n = dynamic_cast<const Entry*>(node))
    return print_entry(out, *n, depth);
  if (const auto* n = dynamic_cast<const Interface*>(node))
    return print_interface(out, *n, depth);
  if (const auto* n = dynamic_cast<const Equivalence*>(node))
    return print_equivalence(out, *n, depth);
  if (const auto* n = dynamic_cast<const Intrinsic*>(node))
    return print_intrinsic(out, *n, depth);
  if (const auto* n = dynamic_cast<const Param*>(node))
    return print_param(out, *n, depth);
  if (const auto* n = dynamic_cast<const Save*>(node))
    return print_save(out, *n, depth);
  if (const auto* n = dynamic_cast<const IoStmt*>(node))
    return print_io(out, *n, depth);
  if (const auto* n = dynamic_cast<const Continue*>(node))
    return print_continue(out, *n, depth);
  if (const auto* n = dynamic_cast<const Return*>(node))
    return print_return(out, *n, depth);
  if (const auto* n = dynamic_cast<const Call*>(node))
    return print_call(out, *n, depth);
  if (const auto* n = dynamic_cast<const Lit*>(node))
    return print_lit(out, *n, depth);
  if (const auto* n = dynamic_cast<const Indexing*>(node))
    return print_indexing(out, *n, depth);
  if (const auto* n = dynamic_cast<const Decl*>(node))
    return print_decl(out, *n, depth);
  if (const auto* n = dynamic_cast<const IndexList*>(node))
    return print_indexlist(out, *n, depth);
  if (const auto* n = dynamic_cast<const Triplet*>(node))
    return print_triplet(out, *n, depth);
  if (const auto* n = dynamic_cast<const ArrayConstructor*>(node))
    return print_constructor(out, *n, depth);
  indent(out, depth) << "<unknown ASTNode>\n";
  return {};
}

ASTPrinter::Tasks ASTPrinter::print_cmpstmt(
    s::ostream& out,
    const CmpStmt& stmt,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "CmpStmt [\n";
  for (const ASTNode* node : stmt.stmts)
    todo.push_back(node_task(node, depth + 1));
  todo.push_back(line_task("]", depth));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_prog(
    s::ostream& out,
    const Prog& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Prog { name=\"" << node.name << "\"";
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  todo.push_back(block_task(node.body, depth + 1));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_sub(
    s::ostream& out,
    const Sub& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Sub { name=\"" << node.name << "\"";
  if (!node.parameters.empty()) {
    out << ", params=[";
    for (size_t i = 0; i < node.parameters.size(); ++i) {
      if (i > 0) out << ", ";
      out << node.parameters[i];
    }
    out << "]";
  }
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  todo.push_back(block_task(node.body, depth + 1));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_function(
    s::ostream& out,
    const Function& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Function { name=\"" << node.name << "\"";
  if (!node.parameters.empty()) {
    out << ", params=[";
    for (size_t i = 0; i < node.parameters.size(); ++i) {
      if (i > 0) out << ", ";
      out << node.parameters[i];
    }
    out << "]";
  }
  out << ", return_type=";
  print_type(out, node.return_type);
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  if (node.length != nullptr) {
    todo.push_back(line_task("length:", depth + 1));
    todo.push_back(node_task(node.length, depth + 2));
  }
  todo.push_back(block_task(node.body, depth + 1));
  return todo;
}

// conditions[i] guards blocks[i]; a block past the last condition is the
// ELSE block. ELSE IF and ELSE labels are their blocks' labels.
ASTPrinter::Tasks ASTPrinter::print_if(
    s::ostream& out,
    const If& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "If";
  if (node.label != kInvalidLabel)
    out << " { label=" << node.label << " }";
  out << "\n";
  todo.push_back(line_task("condition:", depth + 1));
  todo.push_back(node_task(node.conditions.at(0), depth + 2));
  todo.push_back(line_task("body:", depth + 1));
  todo.push_back(block_task(node.blocks.at(0), depth + 2));
  for (size_t i = 1; i < node.blocks.size(); ++i) {
    const CmpStmt& block = node.blocks[i];
    bool else_if = i < node.conditions.size();
    s::string line = else_if ? "elseif" : "else";
    if (block.label != kInvalidLabel)
      line += " { label=" + s::to_string(block.label) + " }";
    todo.push_back(line_task(line + ":", depth + 1));
    if (else_if) {
      todo.push_back(line_task("condition:", depth + 2));
      todo.push_back(node_task(node.conditions[i], depth + 3));
    }
    todo.push_back(block_task(block, depth + 2));
  }
  return todo;
}

// " { terminal=T, label=L }" with the parts that are set
s::ostream& ASTPrinter::print_loop_labels(
    s::ostream& out,
    int terminal,
    int label) const
{
  if (terminal == kInvalidLabel and label == kInvalidLabel) return out;
  out << " {";
  if (terminal != kInvalidLabel)
    out << " terminal=" << terminal;
  if (terminal != kInvalidLabel and label != kInvalidLabel)
    out << ",";
  if (label != kInvalidLabel)
    out << " label=" << label;
  return out << " }";
}

ASTPrinter::Tasks ASTPrinter::print_do(
    s::ostream& out,
    const Do& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Do";
  print_loop_labels(out, node.terminal, node.label) << "\n";
  todo.push_back(line_task("variable:", depth + 1));
  todo.push_back(node_task(node.variable, depth + 2));
  todo.push_back(line_task("first:", depth + 1));
  todo.push_back(node_task(node.first, depth + 2));
  todo.push_back(line_task("last:", depth + 1));
  todo.push_back(node_task(node.last, depth + 2));
  if (node.step != nullptr) {
    todo.push_back(line_task("step:", depth + 1));
    todo.push_back(node_task(node.step, depth + 2));
  }
  todo.push_back(line_task("body:", depth + 1));
  todo.push_back(block_task(node.body, depth + 2));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_do_while(
    s::ostream& out,
    const DoWhile& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "DoWhile";
  print_loop_labels(out, node.terminal, node.label) << "\n";
  todo.push_back(line_task("condition:", depth + 1));
  todo.push_back(node_task(node.condition, depth + 2));
  todo.push_back(line_task("body:", depth + 1));
  todo.push_back(block_task(node.body, depth + 2));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_computed_goto(
    s::ostream& out,
    const ComputedGoto& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "ComputedGoto { labels=[";
  for (size_t i = 0; i < node.labels.size(); ++i)
    out << (i > 0 ? ", " : "") << node.labels[i];
  out << "]";
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  todo.push_back(line_task("index:", depth + 1));
  todo.push_back(node_task(node.index, depth + 2));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_arith_if(
    s::ostream& out,
    const ArithIf& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "ArithIf { labels=[" << node.labels[0] << ", "
                     << node.labels[1] << ", " << node.labels[2] << "]";
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  todo.push_back(line_task("expr:", depth + 1));
  todo.push_back(node_task(node.expr, depth + 2));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_assign_label(
    s::ostream& out,
    const AssignLabel& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "AssignLabel { target=" << node.target;
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  todo.push_back(line_task("variable:", depth + 1));
  todo.push_back(node_task(node.variable, depth + 2));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_assign(
    s::ostream& out,
    const Assign& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Assign";
  if (node.label != kInvalidLabel)
    out << " { label=" << node.label << " }";
  out << "\n";
  todo.push_back(line_task("variable:", depth + 1));
  todo.push_back(node_task(node.variable, depth + 2));
  todo.push_back(line_task("expr:", depth + 1));
  todo.push_back(node_task(node.expr, depth + 2));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_binaryop(
    s::ostream& out,
    const BinaryOp& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "BinaryOp { op=" << bop_name(node.op)
                     << ", rtype=";
  print_type(out, node.rtype);
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  todo.push_back(line_task("left:", depth + 1));
  todo.push_back(node_task(node.left, depth + 2));
  todo.push_back(line_task("right:", depth + 1));
  todo.push_back(node_task(node.right, depth + 2));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_unaryop(
    s::ostream& out,
    const UnaryOp& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "UnaryOp { op=" << uop_name(node.op)
                     << ", rtype=";
  print_type(out, node.rtype);
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  todo.push_back(line_task("expr:", depth + 1));
  todo.push_back(node_task(node.expr, depth + 2));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_var(
    s::ostream& out,
    const Var& node,
    int depth) const
{
  indent(out, depth) << "Var { name=\"" << node.name
                     << "\", type=";
  print_type(out, node.rtype);
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  return {};
}

ASTPrinter::Tasks ASTPrinter::print_star(
    s::ostream& out,
    const Star& node,
    int depth) const
{
  indent(out, depth) << "Star";
  if (node.label != kInvalidLabel)
    out << " { label=" << node.label << " }";
  out << "\n";
  return {};
}

ASTPrinter::Tasks ASTPrinter::print_implicit(
    s::ostream& out,
    const Implicit& node,
    int depth) const
{
  indent(out, depth) << "Implicit { ";
  if (node.none) {
    out << "NONE";
  } else {
    out << "specs=[";
    for (size_t i = 0; i < node.specs.size(); ++i) {
      if (i > 0) out << ", ";
      print_type(out, node.specs[i].type) << " " << node.specs[i].first;
      if (node.specs[i].last != node.specs[i].first)
        out << "-" << node.specs[i].last;
    }
    out << "]";
  }
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  Tasks todo;
  for (const ASTNode* length : node.lengths) {
    todo.push_back(line_task("length:", depth + 1));
    todo.push_back(node_task(length, depth + 2));
  }
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_goto(
    s::ostream& out,
    const Goto& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Goto { labels=[";
  for (size_t i = 0; i < node.labels.size(); ++i) {
    if (i > 0) out << ", ";
    out << node.labels[i];
  }
  out << "]";
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  if (node.var != nullptr) {
    todo.push_back(line_task("var:", depth + 1));
    todo.push_back(node_task(node.var, depth + 2));
  }
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_format(
    s::ostream& out,
    const Format& node,
    int depth) const
{
  indent(out, depth) << "Format { text=\"" << node.text << "\", items=["
                     << format_items_text(node.text, node.items) << "]";
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  return {};
}

ASTPrinter::Tasks ASTPrinter::print_data(
    s::ostream& out,
    const Data& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Data";
  if (node.label != kInvalidLabel)
    out << " { label=" << node.label << " }";
  out << "\n";
  todo.push_back(line_task("variables:", depth + 1));
  for (const ASTNode* var : node.variables)
    todo.push_back(node_task(var, depth + 2));
  if (!node.values.empty()) {
    todo.push_back(line_task("values:", depth + 1));
    for (const ASTNode* val : node.values)
      todo.push_back(node_task(val, depth + 2));
  }
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_common(
    s::ostream& out,
    const Common& node,
    int depth) const
{
  indent(out, depth) << "Common { name=\"" << node.name << "\", variables=[";
  for (size_t i = 0; i < node.variables.size(); ++i) {
    if (i > 0) out << ", ";
    out << node.variables[i];
  }
  out << "]";
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  return {};
}

ASTPrinter::Tasks ASTPrinter::print_external(
    s::ostream& out,
    const External& node,
    int depth) const
{
  indent(out, depth) << "External { procedures=[";
  for (size_t i = 0; i < node.procedures.size(); ++i) {
    if (i > 0) out << ", ";
    out << node.procedures[i];
  }
  out << "]";
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  return {};
}

ASTPrinter::Tasks ASTPrinter::print_dimension(
    s::ostream& out,
    const Dimension& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Dimension { variable=\"" << node.variable << "\"";
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  if (!node.dimensions.empty()) {
    todo.push_back(line_task("dimensions:", depth + 1));
    for (const ASTNode* dim : node.dimensions)
      todo.push_back(node_task(dim, depth + 2));
  }
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_stop(
    s::ostream& out,
    const Stop& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Stop";
  if (node.label != kInvalidLabel)
    out << " { label=" << node.label << " }";
  out << "\n";
  if (node.message != nullptr) {
    todo.push_back(line_task("message:", depth + 1));
    todo.push_back(node_task(node.message, depth + 2));
  }
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_pause(
    s::ostream& out,
    const Pause& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Pause";
  if (node.label != kInvalidLabel)
    out << " { label=" << node.label << " }";
  out << "\n";
  if (node.message != nullptr) {
    todo.push_back(line_task("message:", depth + 1));
    todo.push_back(node_task(node.message, depth + 2));
  }
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_entry(
    s::ostream& out,
    const Entry& node,
    int depth) const
{
  indent(out, depth) << "Entry { name=\"" << node.name << "\"";
  if (node.rtype.type != TY::VOID) {
    out << ", rtype=";
    print_type(out, node.rtype);
  }
  if (!node.parameters.empty()) {
    out << ", params=[";
    for (size_t i = 0; i < node.parameters.size(); ++i) {
      if (i > 0) out << ", ";
      out << node.parameters[i];
    }
    out << "]";
  }
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  return {};
}

ASTPrinter::Tasks ASTPrinter::print_interface(
    s::ostream& out,
    const Interface& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Interface";
  bool named = not node.name.empty();
  if (named) out << " { name=\"" << node.name << "\"";
  if (node.label != kInvalidLabel)
    out << (named ? ", " : " { ") << "label=" << node.label;
  if (named or node.label != kInvalidLabel) out << " }";
  out << "\n";
  for (const ASTNode* body : node.bodies)
    todo.push_back(node_task(body, depth + 1));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_equivalence(
    s::ostream& out,
    const Equivalence& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Equivalence";
  if (node.label != kInvalidLabel)
    out << " { label=" << node.label << " }";
  out << "\n";
  for (const ASTNode* item : node.items)
    todo.push_back(node_task(item, depth + 1));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_intrinsic(
    s::ostream& out,
    const Intrinsic& node,
    int depth) const
{
  indent(out, depth) << "Intrinsic { functions=[";
  for (size_t i = 0; i < node.functions.size(); ++i) {
    if (i > 0) out << ", ";
    out << node.functions[i];
  }
  out << "]";
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  return {};
}

ASTPrinter::Tasks ASTPrinter::print_param(
    s::ostream& out,
    const Param& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Param { name=\"" << node.name << "\", type=";
  print_type(out, node.type);
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  todo.push_back(line_task("value:", depth + 1));
  todo.push_back(node_task(node.value, depth + 2));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_save(
    s::ostream& out,
    const Save& node,
    int depth) const
{
  indent(out, depth) << "Save { variables=[";
  for (size_t i = 0; i < node.variables.size(); ++i) {
    if (i > 0) out << ", ";
    out << node.variables[i];
  }
  out << "], blocks=[";
  for (size_t i = 0; i < node.blocks.size(); ++i) {
    if (i > 0) out << ", ";
    out << node.blocks[i];
  }
  out << "]";
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  return {};
}

const char* ASTPrinter::io_name(const IoStmt& node) const {
  if (dynamic_cast<const Read*>(&node) != nullptr) return "Read";
  if (dynamic_cast<const Write*>(&node) != nullptr) return "Write";
  if (dynamic_cast<const Print*>(&node) != nullptr) return "Print";
  if (dynamic_cast<const Open*>(&node) != nullptr) return "Open";
  if (dynamic_cast<const Close*>(&node) != nullptr) return "Close";
  if (dynamic_cast<const Inquire*>(&node) != nullptr) return "Inquire";
  if (dynamic_cast<const Rewind*>(&node) != nullptr) return "Rewind";
  if (dynamic_cast<const Backspace*>(&node) != nullptr) return "Backspace";
  return "Endfile";
}

const char* ASTPrinter::ios_name(IOS kind) const {
  switch (kind) {
    case IOS::UNIT:        return "UNIT";
    case IOS::FMT:         return "FMT";
    case IOS::REC:         return "REC";
    case IOS::IOSTAT:      return "IOSTAT";
    case IOS::ERR:         return "ERR";
    case IOS::END:         return "END";
    case IOS::FILE:        return "FILE";
    case IOS::STATUS:      return "STATUS";
    case IOS::ACCESS:      return "ACCESS";
    case IOS::FORM:        return "FORM";
    case IOS::RECL:        return "RECL";
    case IOS::BLANK:       return "BLANK";
    case IOS::EXIST:       return "EXIST";
    case IOS::OPENED:      return "OPENED";
    case IOS::NUMBER:      return "NUMBER";
    case IOS::NAMED:       return "NAMED";
    case IOS::NAME:        return "NAME";
    case IOS::SEQUENTIAL:  return "SEQUENTIAL";
    case IOS::DIRECT:      return "DIRECT";
    case IOS::FORMATTED:   return "FORMATTED";
    case IOS::UNFORMATTED: return "UNFORMATTED";
    case IOS::NEXTREC:     return "NEXTREC";
    case IOS::ACTION:      return "ACTION";
    case IOS::POSITION:    return "POSITION";
    default:               return "UNKNOWN";
  }
}

// A label-valued specifier prints as NAME=label on one line; others print
// their value below "NAME:".
ASTPrinter::Tasks ASTPrinter::print_io(
    s::ostream& out,
    const IoStmt& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << io_name(node);
  if (node.label != kInvalidLabel)
    out << " { label=" << node.label << " }";
  out << "\n";
  for (const IoSpec& spec : node.specs) {
    s::string name = ios_name(spec.kind);
    if (spec.value == nullptr) {
      todo.push_back(
          line_task(name + "=" + s::to_string(spec.target), depth + 1));
      continue;
    }
    todo.push_back(line_task(name + ":", depth + 1));
    todo.push_back(node_task(spec.value, depth + 2));
  }
  if (node.format != nullptr) {
    todo.push_back(line_task("format:", depth + 1));
    todo.push_back(node_task(node.format, depth + 2));
  }
  if (not node.items.empty()) {
    todo.push_back(line_task("items:", depth + 1));
    for (const ASTNode* item : node.items)
      todo.push_back(node_task(item, depth + 2));
  }
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_continue(
    s::ostream& out,
    const Continue& node,
    int depth) const
{
  indent(out, depth) << "Continue";
  if (node.label != kInvalidLabel)
    out << " { label=" << node.label << " }";
  out << "\n";
  return {};
}

ASTPrinter::Tasks ASTPrinter::print_return(
    s::ostream& out,
    const Return& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Return";
  if (node.label != kInvalidLabel)
    out << " { label=" << node.label << " }";
  out << "\n";
  if (node.expr != nullptr) {
    todo.push_back(line_task("expr:", depth + 1));
    todo.push_back(node_task(node.expr, depth + 2));
  }
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_call(
    s::ostream& out,
    const Call& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Call { name=\"" << node.name
                     << "\", rtype=";
  print_type(out, node.rtype);
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  if (!node.arguments.empty()) {
    todo.push_back(line_task("arguments:", depth + 1));
    for (const ASTNode* arg : node.arguments)
      todo.push_back(arg != nullptr ? node_task(arg, depth + 2)
                                    : line_task("(omitted)", depth + 2));
  }
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_lit(
    s::ostream& out,
    const Lit& node,
    int depth) const
{
  indent(out, depth) << "Lit { type=";
  print_type(out, node.type) << ", value=\"" << node.value << "\"";
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  return {};
}

ASTPrinter::Tasks ASTPrinter::print_indexing(
    s::ostream& out,
    const Indexing& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Indexing { rtype=";
  print_type(out, node.rtype);
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  todo.push_back(line_task("variable:", depth + 1));
  todo.push_back(node_task(node.variable, depth + 2));
  if (node.indexes != nullptr) {
    todo.push_back(line_task("indexes:", depth + 1));
    todo.push_back(node_task(node.indexes, depth + 2));
  }
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_triplet(
    s::ostream& out,
    const Triplet& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Triplet\n";
  auto part = [&](const char* name, const ASTNode* expr) {
    if (expr == nullptr) return;
    todo.push_back(line_task(name, depth + 1));
    todo.push_back(node_task(expr, depth + 2));
  };
  part("first:", node.first);
  part("last:", node.last);
  part("step:", node.step);
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_constructor(
    s::ostream& out,
    const ArrayConstructor& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "ArrayConstructor { type=";
  print_type(out, node.rtype) << ", typed="
      << (node.typed ? "true" : "false") << " }\n";
  if (node.length != nullptr) {
    todo.push_back(line_task("length:", depth + 1));
    todo.push_back(node_task(node.length, depth + 2));
  }
  todo.push_back(line_task("items:", depth + 1));
  for (const ASTNode* item : node.items)
    todo.push_back(node_task(item, depth + 2));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_decl(
    s::ostream& out,
    const Decl& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Decl { type=";
  print_type(out, node.type) << ", name=\"" << node.name << "\"";
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  if (node.sizes != nullptr) {
    todo.push_back(line_task("sizes:", depth + 1));
    todo.push_back(node_task(node.sizes, depth + 2));
  }
  if (node.length != nullptr) {
    todo.push_back(line_task("length:", depth + 1));
    todo.push_back(node_task(node.length, depth + 2));
  }
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_indexlist(
    s::ostream& out,
    const IndexList& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "IndexList";
  if (node.label != kInvalidLabel)
    out << " { label=" << node.label << " }";
  out << "\n";
  for (const ASTNode* idx : node.indexes)
    todo.push_back(node_task(idx, depth + 1));
  return todo;
}

// TYPE, TYPE*n or CHARACTER*(*); the default kind's size is not shown.
s::ostream& ASTPrinter::print_type(s::ostream& out, FunType type) const {
  out << ty_name(type.type);
  if (type.varlen) return out << "*(*)";
  if (type.size != default_size(type.type)) out << "*" << type.size;
  return out;
}

s::ostream& ASTPrinter::print_params(
    s::ostream& out,
    const s::vector<s::string_view>& params) const
{
  out << ", params=[";
  for (size_t i = 0; i < params.size(); ++i) {
    if (i > 0) out << ", ";
    out << params[i];
  }
  return out << "]";
}

ASTPrinter::Tasks ASTPrinter::print_transunit(
    s::ostream& out,
    const TransUnit& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "TransUnit\n";
  for (const ASTNode* unit : node.units)
    todo.push_back(node_task(unit, depth + 1));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_blockdata(
    s::ostream& out,
    const BlockData& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "BlockData { name=\"" << node.name << "\"";
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  todo.push_back(block_task(node.body, depth + 1));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_substring(
    s::ostream& out,
    const Substring& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Substring { rtype=";
  print_type(out, node.rtype);
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  todo.push_back(line_task("target:", depth + 1));
  todo.push_back(node_task(node.target, depth + 2));
  todo.push_back(line_task("first:", depth + 1));
  todo.push_back(node_task(node.first, depth + 2));
  todo.push_back(line_task("last:", depth + 1));
  todo.push_back(node_task(node.last, depth + 2));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_stmtfunc(
    s::ostream& out,
    const StmtFunc& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "StmtFunc { name=\"" << node.name << "\"";
  print_params(out, node.parameters);
  out << ", rtype=";
  print_type(out, node.rtype);
  if (node.label != kInvalidLabel)
    out << ", label=" << node.label;
  out << " }\n";
  todo.push_back(line_task("expr:", depth + 1));
  todo.push_back(node_task(node.expr, depth + 2));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_bound(
    s::ostream& out,
    const Bound& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Bound\n";
  if (node.lower != nullptr) {
    todo.push_back(line_task("lower:", depth + 1));
    todo.push_back(node_task(node.lower, depth + 2));
  }
  todo.push_back(line_task("upper:", depth + 1));
  todo.push_back(node_task(node.upper, depth + 2));
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_implied_do(
    s::ostream& out,
    const ImpliedDo& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "ImpliedDo\n";
  todo.push_back(line_task("items:", depth + 1));
  for (const ASTNode* item : node.items)
    todo.push_back(node_task(item, depth + 2));
  todo.push_back(line_task("variable:", depth + 1));
  todo.push_back(node_task(node.variable, depth + 2));
  todo.push_back(line_task("first:", depth + 1));
  todo.push_back(node_task(node.first, depth + 2));
  todo.push_back(line_task("last:", depth + 1));
  todo.push_back(node_task(node.last, depth + 2));
  if (node.step != nullptr) {
    todo.push_back(line_task("step:", depth + 1));
    todo.push_back(node_task(node.step, depth + 2));
  }
  return todo;
}

ASTPrinter::Tasks ASTPrinter::print_repeat(
    s::ostream& out,
    const Repeat& node,
    int depth) const
{
  Tasks todo;
  indent(out, depth) << "Repeat\n";
  todo.push_back(line_task("count:", depth + 1));
  todo.push_back(node_task(node.count, depth + 2));
  todo.push_back(line_task("value:", depth + 1));
  todo.push_back(node_task(node.value, depth + 2));
  return todo;
}

s::ostream& ASTPrinter::print(s::ostream& out, const ASTNode* root) const {
  return run(out, node_task(root, 0));
}

s::ostream& ASTPrinter::print(s::ostream& out, const CmpStmt& stmt) const {
  return run(out, block_task(stmt, 0));
}

} // namespace f77i
