#ifndef F77INTERPRET_PARSER_AST_H
#define F77INTERPRET_PARSER_AST_H

#include <cassert>

#include <array>
#include <optional>
#include <string_view>
#include <vector>

#include <alias.h>
#include <fun_type.h>
#include <symbol_table.h>

#define DELETE_IF(ptr) do { if ((ptr) != nullptr) delete (ptr); } while (false)

namespace f77i {

enum class BOP : int {
  ADD, SUB, MUL, DIV, POW, EQ, NE, GT, GE, LT, LE, AND, OR, NOT, EQV, NEQV, CAT, UNKNOWN
};

enum class UOP : int {
  NEG, POS, NOT, UNKNOWN
};

static constexpr int kInvalidLabel = -1;

struct ASTNode {
  ASTNode() : label(kInvalidLabel) {}
  explicit ASTNode(int label) : label(label) {}
  virtual ~ASTNode() = default;

  int label;
};

struct CmpStmt : ASTNode {
  s::vector<ASTNode*> stmts;

  CmpStmt() = default;
  CmpStmt(CmpStmt&& other) : ASTNode(other.label), stmts(s::move(other.stmts)) {}
  ~CmpStmt() override {
    for (ASTNode* node : stmts) {
      DELETE_IF(node);
    }
  }
};

struct Sub : ASTNode {
  s::string_view name;
  s::vector<s::string_view> parameters;
  CmpStmt body;
  SymbolTable symbols;

  Sub(s::string_view name, s::vector<s::string_view> parameters, CmpStmt&& body, int label = kInvalidLabel)
    : ASTNode(label), name(name), parameters(s::move(parameters)), body(s::move(body)) {}
  ~Sub() override = default;
};

struct Prog : ASTNode {
  s::string_view name;
  CmpStmt body;
  SymbolTable symbols;

  Prog(s::string_view name, CmpStmt&& body, int label = kInvalidLabel)
    : ASTNode(label), name(name), body(s::move(body)) {}
  ~Prog() override = default;
};

// Block IF (IF ... THEN, ELSE IF ... THEN, ELSE, END IF) or logical IF.
// blocks[i] runs when conditions[i] is the first true condition; a last
// extra block is the ELSE block. A logical IF has one condition and one
// block holding its statement. The label of an ELSE IF or ELSE statement is
// its block's label; a labelled END IF is a Continue after the If.
struct If : ASTNode {
  s::vector<ASTNode*> conditions;
  s::vector<CmpStmt> blocks;

  If(ASTNode* condition, int label = kInvalidLabel) : ASTNode(label) {
    conditions.push_back(condition);
    blocks.emplace_back();
  }
  ~If() override {
    for (ASTNode* node : conditions) {
      DELETE_IF(node);
    }
  }
};

// DO [terminal] variable = first, last [, step]; terminal is the label of
// the loop's last statement (which is in body), kInvalidLabel for a DO
// closed by END DO; step is nullptr when omitted.
struct Do : ASTNode {
  ASTNode* variable;
  ASTNode* first;
  ASTNode* last;
  ASTNode* step;
  CmpStmt body;
  int terminal;

  Do(
      ASTNode* variable,
      ASTNode* first,
      ASTNode* last,
      ASTNode* step,
      int terminal,
      int label = kInvalidLabel)
    : ASTNode(label), variable(variable), first(first), last(last),
      step(step), body(), terminal(terminal) {}
  ~Do() override {
    DELETE_IF(variable);
    DELETE_IF(first);
    DELETE_IF(last);
    DELETE_IF(step);
  }
};

// DO [terminal] WHILE (condition), closed by its terminal statement or by
// END DO.
struct DoWhile : ASTNode {
  ASTNode* condition;
  CmpStmt body;
  int terminal;

  DoWhile(ASTNode* condition, int terminal, int label = kInvalidLabel)
    : ASTNode(label), condition(condition), body(), terminal(terminal) {}
  ~DoWhile() override {
    DELETE_IF(condition);
  }
};

struct Function : ASTNode {
  s::string_view name;
  s::vector<s::string_view> parameters;
  FunType return_type;
  CmpStmt body;
  SymbolTable symbols;

  Function(s::string_view name, s::vector<s::string_view> parameters, FunType return_type, CmpStmt&& body, int label = kInvalidLabel)
    : ASTNode(label), name(name), parameters(s::move(parameters)), return_type(return_type), body(s::move(body)) {}
  ~Function() override = default;
};

struct Assign : ASTNode {
  ASTNode* variable;
  ASTNode* expr;

  Assign(ASTNode* variable, ASTNode* expr, int label = kInvalidLabel)
    : ASTNode(label), variable(variable), expr(expr) {}
  ~Assign() override {
    DELETE_IF(variable);
    DELETE_IF(expr);
  }
};

struct BinaryOp : ASTNode {
  BOP op;
  ASTNode* left;
  ASTNode* right;
  FunType rtype;

  BinaryOp(BOP op, ASTNode* left, ASTNode* right, FunType rtype, int label = kInvalidLabel)
    : ASTNode(label), op(op), left(left), right(right), rtype(rtype) {
    assert(op != BOP::UNKNOWN);
  }
  ~BinaryOp() override {
    DELETE_IF(left);
    DELETE_IF(right);
  }
};

struct UnaryOp : ASTNode {
  UOP op;
  ASTNode* expr;
  FunType rtype;

  UnaryOp(UOP op, ASTNode* expr, FunType rtype, int label = kInvalidLabel)
    : ASTNode(label), op(op), expr(expr), rtype(rtype) {
    assert(op != UOP::UNKNOWN);
  }
  ~UnaryOp() override {
    DELETE_IF(expr);
  }
};

struct Var : ASTNode {
  s::string_view name;
  FunType rtype;

  Var(s::string_view name, FunType rtype, int label = kInvalidLabel)
    : ASTNode(label), name(name), rtype(rtype) {}
  ~Var() override = default;
};

struct Star : ASTNode {
  Star(int label = kInvalidLabel) : ASTNode(label) {}
  ~Star() override = default;
};

// IMPLICIT type (first-last): one letter range of one IMPLICIT statement.
struct ImplicitSpec {
  FunType type;
  char first;
  char last;
};

// IMPLICIT NONE has no specs.
struct Implicit : ASTNode {
  s::vector<ImplicitSpec> specs;
  bool none;

  Implicit(
      s::vector<ImplicitSpec> specs,
      bool none,
      int label = kInvalidLabel)
    : ASTNode(label), specs(s::move(specs)), none(none) {}
  ~Implicit() override = default;
};

// GO TO label (var nullptr, labels the one target), or assigned GO TO var
// [(labels)] (var a Var, labels empty when no list is given).
struct Goto : ASTNode {
  ASTNode* var;
  s::vector<int> labels;

  Goto(ASTNode* var, s::vector<int> labels, int label = kInvalidLabel)
    : ASTNode(label), var(var), labels(s::move(labels)) {}
  ~Goto() override {
    DELETE_IF(var);
  }
};

// GO TO (labels) [,] index: jumps to labels[index - 1], or falls through
// when index is out of range.
struct ComputedGoto : ASTNode {
  s::vector<int> labels;
  ASTNode* index;

  ComputedGoto(
      s::vector<int> labels,
      ASTNode* index,
      int label = kInvalidLabel)
    : ASTNode(label), labels(s::move(labels)), index(index) {}
  ~ComputedGoto() override {
    DELETE_IF(index);
  }
};

// IF (expr) negative, zero, positive
struct ArithIf : ASTNode {
  ASTNode* expr;
  s::array<int, 3> labels;

  ArithIf(ASTNode* expr, s::array<int, 3> labels, int label = kInvalidLabel)
    : ASTNode(label), expr(expr), labels(labels) {}
  ~ArithIf() override {
    DELETE_IF(expr);
  }
};

// ASSIGN target TO variable; variable is a Var.
struct AssignLabel : ASTNode {
  ASTNode* variable;
  int target;

  AssignLabel(ASTNode* variable, int target, int label = kInvalidLabel)
    : ASTNode(label), variable(variable), target(target) {}
  ~AssignLabel() override {
    DELETE_IF(variable);
  }
};

// *target, an alternate return argument of a CALL.
struct AltReturn : ASTNode {
  int target;

  explicit AltReturn(int target) : ASTNode(), target(target) {}
  ~AltReturn() override = default;
};

struct Format : ASTNode {
  s::vector<s::string_view> specification;

  Format(s::vector<s::string_view> specification, int label = kInvalidLabel)
    : ASTNode(label), specification(s::move(specification)) {}
  ~Format() override = default;
};

// One nlist /clist/ pair of a DATA statement, or the /clist/ of a type
// statement entity. variables are Var (a whole array when the name is one),
// Indexing, Substring and ImpliedDo nodes; values are constants (Lit, a
// signed Lit as UnaryOp, a PARAMETER Var) or Repeat nodes.
struct Data : ASTNode {
  s::vector<ASTNode*> variables;
  s::vector<ASTNode*> values;

  Data(
      s::vector<ASTNode*> variables,
      s::vector<ASTNode*> values,
      int label = kInvalidLabel)
    : ASTNode(label), variables(s::move(variables)), values(s::move(values)) {}
  ~Data() override {
    for (ASTNode* node : variables) {
      DELETE_IF(node);
    }
    for (ASTNode* node : values) {
      DELETE_IF(node);
    }
  }
};

// r*c in a DATA value list; count is an INTEGER Lit or a PARAMETER Var.
struct Repeat : ASTNode {
  ASTNode* count;
  ASTNode* value;

  Repeat(ASTNode* count, ASTNode* value, int label = kInvalidLabel)
    : ASTNode(label), count(count), value(value) {}
  ~Repeat() override {
    DELETE_IF(count);
    DELETE_IF(value);
  }
};

// (items, variable = first, last [, step]) in a DATA or I/O list; step is
// nullptr when omitted.
struct ImpliedDo : ASTNode {
  s::vector<ASTNode*> items;
  ASTNode* variable;
  ASTNode* first;
  ASTNode* last;
  ASTNode* step;

  ImpliedDo(
      s::vector<ASTNode*> items,
      ASTNode* variable,
      ASTNode* first,
      ASTNode* last,
      ASTNode* step,
      int label = kInvalidLabel)
    : ASTNode(label), items(s::move(items)), variable(variable),
      first(first), last(last), step(step) {}
  ~ImpliedDo() override {
    for (ASTNode* node : items) {
      DELETE_IF(node);
    }
    DELETE_IF(variable);
    DELETE_IF(first);
    DELETE_IF(last);
    DELETE_IF(step);
  }
};

// [lower:]upper of one array dimension; lower is nullptr for the default 1,
// upper is a Star for an assumed-size last dimension.
struct Bound : ASTNode {
  ASTNode* lower;
  ASTNode* upper;

  Bound(ASTNode* lower, ASTNode* upper, int label = kInvalidLabel)
    : ASTNode(label), lower(lower), upper(upper) {}
  ~Bound() override {
    DELETE_IF(lower);
    DELETE_IF(upper);
  }
};

// One block of a COMMON statement; name is empty for blank common. Array
// declarators in the list become Dimension nodes placed before it.
struct Common : ASTNode {
  s::string_view name;
  s::vector<s::string_view> variables;

  Common(s::string_view name = {}, s::vector<s::string_view> variables = {}, int label = kInvalidLabel)
    : ASTNode(label), name(name), variables(s::move(variables)) {}
  ~Common() override = default;
};

struct External : ASTNode {
  s::vector<s::string_view> procedures;

  External(s::vector<s::string_view> procedures = {}, int label = kInvalidLabel)
    : ASTNode(label), procedures(s::move(procedures)) {}
  ~External() override = default;
};

// One array declarator of a DIMENSION (or COMMON) statement; dimensions are
// Bound nodes.
struct Dimension : ASTNode {
  s::string_view variable;
  s::vector<ASTNode*> dimensions;

  Dimension(s::string_view variable = {}, s::vector<ASTNode*> dimensions = {}, int label = kInvalidLabel)
    : ASTNode(label), variable(variable), dimensions(s::move(dimensions)) {}
  ~Dimension() override {
    for (ASTNode* node : dimensions) {
      DELETE_IF(node);
    }
  }
};

// STOP [code]; code is an INTEGER or CHARACTER expression, nullptr when
// omitted.
struct Stop : ASTNode {
  ASTNode* message;

  Stop(ASTNode* message = nullptr, int label = kInvalidLabel)
    : ASTNode(label), message(message) {}
  ~Stop() override {
    DELETE_IF(message);
  }
};

// PAUSE [code], with code as for Stop.
struct Pause : ASTNode {
  ASTNode* message;

  Pause(ASTNode* message = nullptr, int label = kInvalidLabel)
    : ASTNode(label), message(message) {}
  ~Pause() override {
    DELETE_IF(message);
  }
};

// ENTRY name [(parameters)]; a "*" parameter is an alternate return
// dummy. rtype is the entry's result type in a FUNCTION (known at END), VOID
// in a SUBROUTINE.
struct Entry : ASTNode {
  s::string_view name;
  s::vector<s::string_view> parameters;
  FunType rtype;

  Entry(
      s::string_view name,
      s::vector<s::string_view> parameters,
      int label = kInvalidLabel)
    : ASTNode(label), name(name), parameters(s::move(parameters)),
      rtype(TY::VOID) {}
  ~Entry() override = default;
};

struct Interface : ASTNode {
  s::string_view name;
  s::vector<s::string_view> parameters;

  Interface(s::string_view name, s::vector<s::string_view> parameters, int label = kInvalidLabel)
    : ASTNode(label), name(name), parameters(s::move(parameters)) {}
  ~Interface() override = default;
};

// One parenthesized group of an EQUIVALENCE statement: Var, Indexing and
// Substring nodes with constant subscripts.
struct Equivalence : ASTNode {
  s::vector<ASTNode*> items;

  Equivalence(s::vector<ASTNode*> items, int label = kInvalidLabel)
    : ASTNode(label), items(s::move(items)) {}
  ~Equivalence() override {
    for (ASTNode* node : items) {
      DELETE_IF(node);
    }
  }
};

struct Intrinsic : ASTNode {
  s::vector<s::string_view> functions;

  Intrinsic(s::vector<s::string_view> functions = {}, int label = kInvalidLabel)
    : ASTNode(label), functions(s::move(functions)) {}
  ~Intrinsic() override = default;
};

// One name = value of a PARAMETER statement; type is the constant's type
// (declared or implicit when the statement was parsed). The parser caches
// the folded value converted to type, when it can fold it: int_value for an
// INTEGER constant, real_value for a REAL or DOUBLE one.
struct Param : ASTNode {
  s::string_view name;
  ASTNode* value;
  s::optional<long long> int_value;
  s::optional<double> real_value;
  FunType type;

  Param(
      s::string_view name,
      ASTNode* value,
      FunType type,
      int label = kInvalidLabel)
    : ASTNode(label), name(name), value(value), int_value(), real_value(),
      type(type) {}
  ~Param() override {
    DELETE_IF(value);
  }
};

// SAVE with neither variables nor /blocks/ saves everything.
struct Save : ASTNode {
  s::vector<s::string_view> variables;
  s::vector<s::string_view> blocks;

  Save(
      s::vector<s::string_view> variables = {},
      s::vector<s::string_view> blocks = {},
      int label = kInvalidLabel)
    : ASTNode(label), variables(s::move(variables)), blocks(s::move(blocks)) {}
  ~Save() override = default;
};

struct Close : ASTNode {
  ASTNode* unit;
  ASTNode* status;

  Close(ASTNode* unit = nullptr, ASTNode* status = nullptr, int label = kInvalidLabel)
    : ASTNode(label), unit(unit), status(status) {}
  ~Close() override {
    DELETE_IF(unit);
    DELETE_IF(status);
  }
};

struct Open : ASTNode {
  ASTNode* unit;
  ASTNode* file;
  ASTNode* status;
  ASTNode* access;
  ASTNode* form;
  ASTNode* recl;
  ASTNode* blank;

  Open(ASTNode* unit = nullptr, ASTNode* file = nullptr, ASTNode* status = nullptr,
       ASTNode* access = nullptr, ASTNode* form = nullptr, ASTNode* recl = nullptr,
       ASTNode* blank = nullptr, int label = kInvalidLabel)
    : ASTNode(label), unit(unit), file(file), status(status),
      access(access), form(form), recl(recl), blank(blank) {}
  ~Open() override {
    DELETE_IF(unit);
    DELETE_IF(file);
    DELETE_IF(status);
    DELETE_IF(access);
    DELETE_IF(form);
    DELETE_IF(recl);
    DELETE_IF(blank);
  }
};

struct Read : ASTNode {
  ASTNode* unit;
  ASTNode* format;
  s::vector<ASTNode*> variables;

  Read(ASTNode* unit = nullptr, ASTNode* format = nullptr, s::vector<ASTNode*> variables = {}, int label = kInvalidLabel)
    : ASTNode(label), unit(unit), format(format), variables(s::move(variables)) {}
  ~Read() override {
    DELETE_IF(unit);
    DELETE_IF(format);
    for (ASTNode* node : variables) {
      DELETE_IF(node);
    }
  }
};

struct Write : ASTNode {
  ASTNode* unit;
  ASTNode* format;
  s::vector<ASTNode*> variables;

  Write(ASTNode* unit = nullptr, ASTNode* format = nullptr, s::vector<ASTNode*> variables = {}, int label = kInvalidLabel)
    : ASTNode(label), unit(unit), format(format), variables(s::move(variables)) {}
  ~Write() override {
    DELETE_IF(unit);
    DELETE_IF(format);
    for (ASTNode* node : variables) {
      DELETE_IF(node);
    }
  }
};

struct Print : ASTNode {
  ASTNode* format;
  s::vector<ASTNode*> variables;

  Print(ASTNode* format = nullptr, s::vector<ASTNode*> variables = {}, int label = kInvalidLabel)
    : ASTNode(label), format(format), variables(s::move(variables)) {}
  ~Print() override {
    DELETE_IF(format);
    for (ASTNode* node : variables) {
      DELETE_IF(node);
    }
  }
};

struct Continue : ASTNode {
  Continue(int label = kInvalidLabel) : ASTNode(label) {}
  ~Continue() override = default;
};

// RETURN [expr]; expr is the INTEGER alternate return index of a
// SUBROUTINE, nullptr for a plain RETURN.
struct Return : ASTNode {
  ASTNode* expr;
  FunType rtype;

  Return(ASTNode* expr, int label = kInvalidLabel)
    : ASTNode(label), expr(expr), rtype(TY::UNKNOWN) {}
  ~Return() override {
    DELETE_IF(expr);
  }
};

struct Call : ASTNode {
  s::string_view name;
  s::vector<ASTNode*> arguments;
  FunType rtype;

  Call(s::string_view name, s::vector<ASTNode*>&& arguments, FunType rtype, int label = kInvalidLabel)
    : ASTNode(label), name(name), arguments(s::move(arguments)), rtype(rtype) {}
  ~Call() override {
    for (ASTNode* node : arguments) {
      DELETE_IF(node);
    }
  }
};

struct Lit : ASTNode {
  FunType type;
  s::string_view value;

  Lit(FunType type, s::string_view value, int label = kInvalidLabel)
    : ASTNode(label), type(type), value(value) {}
  ~Lit() override = default;
};

struct IndexList : ASTNode {
  s::vector<ASTNode*> indexes;

  IndexList(s::vector<ASTNode*>&& indexes, int label = kInvalidLabel)
    : ASTNode(label), indexes(s::move(indexes)) {}
  ~IndexList() override {
    for (ASTNode* node : indexes) {
      DELETE_IF(node);
    }
  }
};

struct Indexing : ASTNode {
  Var* variable;
  IndexList* indexes;
  FunType rtype;

  Indexing(Var* variable, IndexList* indexes, FunType rtype, int label = kInvalidLabel)
    : ASTNode(label), variable(variable), indexes(indexes), rtype(rtype) {}
  ~Indexing() override {
    DELETE_IF(variable);
    DELETE_IF(indexes);
  }
};

// One entity of a type statement; sizes holds its Bound nodes, nullptr for
// a scalar.
struct Decl : ASTNode {
  FunType type;
  s::string_view name;
  IndexList* sizes;

  Decl(FunType type, s::string_view name, IndexList* sizes, int label = kInvalidLabel)
    : ASTNode(label), type(type), name(name), sizes(sizes) {}
  ~Decl() override {
    DELETE_IF(sizes);
  }
};

// Root of a parsed source file. Token string_views in the tree point into
// the source buffer, which must outlive the tree.
struct TransUnit : ASTNode {
  s::vector<ASTNode*> units;

  TransUnit() = default;
  ~TransUnit() override {
    for (ASTNode* node : units) {
      DELETE_IF(node);
    }
  }
};

struct BlockData : ASTNode {
  s::string_view name;
  CmpStmt body;
  SymbolTable symbols;

  BlockData(s::string_view name, CmpStmt&& body, int label = kInvalidLabel)
    : ASTNode(label), name(name), body(s::move(body)) {}
  ~BlockData() override = default;
};

// variable(first:last); target is a Var or an Indexing, first and last are
// nullptr when omitted.
struct Substring : ASTNode {
  ASTNode* target;
  ASTNode* first;
  ASTNode* last;
  FunType rtype;

  Substring(
      ASTNode* target,
      ASTNode* first,
      ASTNode* last,
      FunType rtype,
      int label = kInvalidLabel)
    : ASTNode(label), target(target), first(first), last(last), rtype(rtype) {}
  ~Substring() override {
    DELETE_IF(target);
    DELETE_IF(first);
    DELETE_IF(last);
  }
};

struct StmtFunc : ASTNode {
  s::string_view name;
  s::vector<s::string_view> parameters;
  ASTNode* expr;
  FunType rtype;

  StmtFunc(
      s::string_view name,
      s::vector<s::string_view> parameters,
      ASTNode* expr,
      FunType rtype,
      int label = kInvalidLabel)
    : ASTNode(label), name(name), parameters(s::move(parameters)),
      expr(expr), rtype(rtype) {}
  ~StmtFunc() override {
    DELETE_IF(expr);
  }
};

} // namespace f77i

#undef DELETE_IF

#endif // F77INTERPRET_PARSER_AST_H
