#ifndef F77INTERPRET_PARSER_AST_H
#define F77INTERPRET_PARSER_AST_H

#include <cassert>
#include <cstdint>

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <alias.h>
#include <constant_array.h>
#include <format.h>
#include <fun_type.h>
#include <symbol_table.h>

namespace f77i {

// one byte: an operator node keeps it in the padding after its FunType
enum class BOP : s::uint8_t {
  ADD, SUB, MUL, DIV, POW, EQ, NE, GT, GE, LT, LE, AND, OR, NOT, EQV, NEQV, CAT, UNKNOWN
};

// PAREN: the parentheses of an actual argument (X), a value and not the
// variable X; elsewhere parentheses leave no node
enum class UOP : s::uint8_t {
  NEG, POS, NOT, PAREN, UNKNOWN
};

static constexpr int kInvalidLabel = -1;

// A node owns the nodes its pointers (and CmpStmt bodies) point to. A tree
// is freed without recursion, since deep ones (300000 nested DO WHILE
// loops, a sum of 100000 terms) would overflow the stack: a node's
// destructor detaches its children (take_children) and deletes them from a
// worklist, detaching theirs first, so each child's own destructor finds
// nothing left to delete.
struct ASTNode {
  ASTNode() : label(kInvalidLabel) {}
  explicit ASTNode(int label) : label(label) {}
  virtual ~ASTNode();

  // Moves the pointers to the nodes this node owns to out and leaves none
  // behind.
  virtual void take_children(s::vector<ASTNode*>& /*out*/) {}
  // Whether this is a Triplet: every subscript is asked, and a dynamic_cast
  // that fails takes much longer.
  virtual bool is_triplet() const { return false; }
  // The same for an ArrayConstructor, and for an array element or section, or
  // a substring of one, with such a node in its subscripts.
  virtual bool is_constructor() const { return false; }
  virtual bool indexes_constructor() const { return false; }
  // an element or a section of a PARAMETER
  virtual bool is_param_element() const { return false; }

  int label;
  // 1-based physical line a statement starts at, 0 in other nodes; a
  // branch of an If has that of its ELSE IF or ELSE
  int line = 0;

protected:
  // In the destructor of a node that owns others.
  void delete_children() {
    s::vector<ASTNode*> nodes;
    take_children(nodes);
    while (not nodes.empty()) {
      ASTNode* node = nodes.back();
      nodes.pop_back();
      node->take_children(nodes);
      delete node;
    }
  }
  template <typename T>
  static void take(s::vector<ASTNode*>& out, T*& child) {
    if (child != nullptr) out.push_back(child);
    child = nullptr;
  }
  static void take_all(
      s::vector<ASTNode*>& out,
      s::vector<ASTNode*>& list)
  {
    for (ASTNode* node : list)
      if (node != nullptr) out.push_back(node);
    list.clear();
  }
};

struct CmpStmt : ASTNode {
  s::vector<ASTNode*> stmts;

  CmpStmt() = default;
  CmpStmt(CmpStmt&& other) : ASTNode(other.label), stmts(s::move(other.stmts)) {
    line = other.line;
  }
  ~CmpStmt() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take_all(out, stmts);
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
  ~If() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take_all(out, conditions);
    for (CmpStmt& block : blocks)
      take_all(out, block.stmts);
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
  ~Do() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, variable);
    take(out, first);
    take(out, last);
    take(out, step);
    take_all(out, body.stmts);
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
  ~DoWhile() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, condition);
    take_all(out, body.stmts);
  }
};

struct Function : ASTNode {
  s::string_view name;
  s::vector<s::string_view> parameters;
  FunType return_type;
  // the length expression of a CHARACTER*(N) FUNCTION header that is not
  // constant (return_type is then CHARACTER*(*), as in Decl), else nullptr
  ASTNode* length = nullptr;
  CmpStmt body;
  SymbolTable symbols;

  Function(s::string_view name, s::vector<s::string_view> parameters, FunType return_type, CmpStmt&& body, int label = kInvalidLabel)
    : ASTNode(label), name(name), parameters(s::move(parameters)), return_type(return_type), body(s::move(body)) {}
  ~Function() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, length);
  }
};

struct Assign : ASTNode {
  ASTNode* variable;
  ASTNode* expr;

  Assign(ASTNode* variable, ASTNode* expr, int label = kInvalidLabel)
    : ASTNode(label), variable(variable), expr(expr) {}
  ~Assign() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, variable);
    take(out, expr);
  }
};

struct BinaryOp : ASTNode {
  ASTNode* left;
  ASTNode* right;
  [[no_unique_address]] FunType rtype;
  BOP op;

  BinaryOp(BOP op, ASTNode* left, ASTNode* right, FunType rtype, int label = kInvalidLabel)
    : ASTNode(label), left(left), right(right), rtype(rtype), op(op) {
    assert(op != BOP::UNKNOWN);
  }
  ~BinaryOp() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, left);
    take(out, right);
  }
};

struct UnaryOp : ASTNode {
  ASTNode* expr;
  [[no_unique_address]] FunType rtype;
  UOP op;

  UnaryOp(UOP op, ASTNode* expr, FunType rtype, int label = kInvalidLabel)
    : ASTNode(label), expr(expr), rtype(rtype), op(op) {
    assert(op != UOP::UNKNOWN);
  }
  ~UnaryOp() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, expr);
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

// IMPLICIT NONE has no specs. lengths holds the CHARACTER length expression
// of each spec whose length is not constant (as Decl::length), in order.
struct Implicit : ASTNode {
  s::vector<ImplicitSpec> specs;
  s::vector<ASTNode*> lengths;
  bool none;

  Implicit(
      s::vector<ImplicitSpec> specs,
      bool none,
      int label = kInvalidLabel)
    : ASTNode(label), specs(s::move(specs)), lengths(), none(none) {}
  ~Implicit() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take_all(out, lengths);
  }
};

// GO TO label (var nullptr, labels the one target), or assigned GO TO var
// [(labels)] (var a Var, labels empty when no list is given).
struct Goto : ASTNode {
  ASTNode* var;
  s::vector<int> labels;

  Goto(ASTNode* var, s::vector<int> labels, int label = kInvalidLabel)
    : ASTNode(label), var(var), labels(s::move(labels)) {}
  ~Goto() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, var);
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
  ~ComputedGoto() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, index);
  }
};

// IF (expr) negative, zero, positive
struct ArithIf : ASTNode {
  ASTNode* expr;
  s::array<int, 3> labels;

  ArithIf(ASTNode* expr, s::array<int, 3> labels, int label = kInvalidLabel)
    : ASTNode(label), expr(expr), labels(labels) {}
  ~ArithIf() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, expr);
  }
};

// ASSIGN target TO variable; variable is a Var.
struct AssignLabel : ASTNode {
  ASTNode* variable;
  int target;

  AssignLabel(ASTNode* variable, int target, int label = kInvalidLabel)
    : ASTNode(label), variable(variable), target(target) {}
  ~AssignLabel() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, variable);
  }
};

// *target, an alternate return argument of a CALL.
struct AltReturn : ASTNode {
  int target;

  explicit AltReturn(int target) : ASTNode(), target(target) {}
  ~AltReturn() override = default;
};

// label FORMAT (specification), or the parsed form of a constant
// character format in an I/O statement (label kInvalidLabel). text is the
// specification ( ... ) (a FORMAT statement's continuation lines joined, a
// constant's doubled quotes undone); items index into it.
struct Format : ASTNode {
  s::string text;
  s::vector<FormatItem> items;

  Format(
      s::string text,
      s::vector<FormatItem> items,
      int label = kInvalidLabel)
    : ASTNode(label), text(s::move(text)), items(s::move(items)) {}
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
  ~Data() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take_all(out, variables);
    take_all(out, values);
  }
};

// r*c in a DATA value list; count is an INTEGER Lit or a PARAMETER Var.
struct Repeat : ASTNode {
  ASTNode* count;
  ASTNode* value;

  Repeat(ASTNode* count, ASTNode* value, int label = kInvalidLabel)
    : ASTNode(label), count(count), value(value) {}
  ~Repeat() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, count);
    take(out, value);
  }
};

// (items, variable = first, last [, step]) in a DATA or I/O list or an array
// constructor; step is nullptr when omitted.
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
  ~ImpliedDo() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take_all(out, items);
    take(out, variable);
    take(out, first);
    take(out, last);
    take(out, step);
  }
};

// [lower:]upper of one array dimension; lower is nullptr for the default 1,
// upper is a Star for an assumed-size last dimension.
struct Bound : ASTNode {
  ASTNode* lower;
  ASTNode* upper;

  Bound(ASTNode* lower, ASTNode* upper, int label = kInvalidLabel)
    : ASTNode(label), lower(lower), upper(upper) {}
  ~Bound() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, lower);
    take(out, upper);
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
  ~Dimension() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take_all(out, dimensions);
  }
};

// STOP [code]; code is an INTEGER or CHARACTER expression, nullptr when
// omitted.
struct Stop : ASTNode {
  ASTNode* message;

  Stop(ASTNode* message = nullptr, int label = kInvalidLabel)
    : ASTNode(label), message(message) {}
  ~Stop() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, message);
  }
};

// PAUSE [code], with code as for Stop.
struct Pause : ASTNode {
  ASTNode* message;

  Pause(ASTNode* message = nullptr, int label = kInvalidLabel)
    : ASTNode(label), message(message) {}
  ~Pause() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, message);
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

// INTERFACE [name] ... END INTERFACE [name], a Fortran 90 extension
// (ADR-036): bodies are Function and Sub nodes, each with its own symbol
// table and only specification statements. name is the generic name,
// empty when absent.
struct Interface : ASTNode {
  s::string_view name;
  s::vector<ASTNode*> bodies;

  explicit Interface(s::string_view name, int label = kInvalidLabel)
    : ASTNode(label), name(name), bodies() {}
  ~Interface() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take_all(out, bodies);
  }
};

// One parenthesized group of an EQUIVALENCE statement: Var, Indexing and
// Substring nodes with constant subscripts.
struct Equivalence : ASTNode {
  s::vector<ASTNode*> items;

  Equivalence(s::vector<ASTNode*> items, int label = kInvalidLabel)
    : ASTNode(label), items(s::move(items)) {}
  ~Equivalence() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take_all(out, items);
  }
};

struct Intrinsic : ASTNode {
  s::vector<s::string_view> functions;

  Intrinsic(s::vector<s::string_view> functions = {}, int label = kInvalidLabel)
    : ASTNode(label), functions(s::move(functions)) {}
  ~Intrinsic() override = default;
};

// The value of a constant expression that is computed of arrays.
struct ConstantValue {
  FunType type;
  s::int64_t integer = 0;     // LOGICAL: 0 or 1
  double re = 0;              // also of a REAL
  double im = 0;
  s::string text{};
};

// One name = value of a PARAMETER statement; type is the constant's type
// (declared or implicit when the statement was parsed). The parser caches
// the folded value converted to type, when it can fold it: int_value for an
// INTEGER constant, real_value for a REAL or DOUBLE one or, with imag_value,
// a COMPLEX one. int_value is exact: that of PARAMETER (I = 2147483647 + 1)
// is outside INTEGER*4, as in gfortran, and wraps around at run time. With
// any_kind it is the value for every kind that a KIND argument not folded by
// the parser may have (Parser::kind_free_int). An array has its value in array
// only.
struct Param : ASTNode {
  s::string_view name;
  ASTNode* value;
  s::optional<long long> int_value;
  s::optional<double> real_value;
  s::optional<double> imag_value;
  // its value where one of an array expression needs it (ADR-062)
  mutable s::unique_ptr<const ConstantValue> known;
  s::shared_ptr<const ConstantArray> array;
  FunType type;
  bool any_kind;

  Param(
      s::string_view name,
      ASTNode* value,
      FunType type,
      int label = kInvalidLabel)
    : ASTNode(label), name(name), value(value), int_value(), real_value(),
      imag_value(), known(), array(), type(type), any_kind(false) {}
  ~Param() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, value);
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

// I/O specifier names (F77 12.8, 12.10), plus the Fortran 90 ACTION and
// POSITION of OPEN and INQUIRE that legacy code uses (ADR-030).
enum class IOS : int {
  UNIT, FMT, REC, IOSTAT, ERR, END, FILE, STATUS, ACCESS, FORM, RECL, BLANK,
  EXIST, OPENED, NUMBER, NAMED, NAME, SEQUENTIAL, DIRECT, FORMATTED,
  UNFORMATTED, NEXTREC, ACTION, POSITION,
};

// One specifier of an I/O statement. value is an expression, a variable the
// statement defines, or a Star (UNIT=*, FMT=*); it is nullptr when the
// value is the statement label target (ERR=, END=, FMT=label).
struct IoSpec {
  ASTNode* value;
  int target;
  IOS kind;
};

// Shared shape of the I/O statements. A positional unit or format is stored
// as its UNIT or FMT specifier; READ f and PRINT f have a FMT and no UNIT.
// items is the I/O list (expressions, variables, ImpliedDo nodes); format
// is the parsed constant character format, nullptr otherwise.
struct IoStmt : ASTNode {
  s::vector<IoSpec> specs;
  s::vector<ASTNode*> items;
  Format* format;

  explicit IoStmt(int label = kInvalidLabel)
    : ASTNode(label), specs(), items(), format(nullptr) {}
  ~IoStmt() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    for (IoSpec& spec : specs)
      take(out, spec.value);
    take_all(out, items);
    take(out, format);
  }

  // the specifier of kind, nullptr when absent
  const IoSpec* spec(IOS kind) const {
    for (const IoSpec& sp : specs)
      if (sp.kind == kind) return &sp;
    return nullptr;
  }
};

struct Read : IoStmt {
  explicit Read(int label = kInvalidLabel) : IoStmt(label) {}
};

struct Write : IoStmt {
  explicit Write(int label = kInvalidLabel) : IoStmt(label) {}
};

struct Print : IoStmt {
  explicit Print(int label = kInvalidLabel) : IoStmt(label) {}
};

struct Open : IoStmt {
  explicit Open(int label = kInvalidLabel) : IoStmt(label) {}
};

struct Close : IoStmt {
  explicit Close(int label = kInvalidLabel) : IoStmt(label) {}
};

struct Inquire : IoStmt {
  explicit Inquire(int label = kInvalidLabel) : IoStmt(label) {}
};

struct Rewind : IoStmt {
  explicit Rewind(int label = kInvalidLabel) : IoStmt(label) {}
};

struct Backspace : IoStmt {
  explicit Backspace(int label = kInvalidLabel) : IoStmt(label) {}
};

struct Endfile : IoStmt {
  explicit Endfile(int label = kInvalidLabel) : IoStmt(label) {}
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
  ~Return() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, expr);
  }
};

struct Call : ASTNode {
  s::string_view name;
  // positional: KIND= stands at its position, and an optional argument
  // omitted before it is nullptr (the Y of CMPLX(X, KIND=8))
  s::vector<ASTNode*> arguments;
  // of SUM(SHAPE(A)) and the like where a constant must be: the arguments do
  // not matter any more (Parser::find_value)
  mutable s::unique_ptr<const ConstantValue> known;
  FunType rtype;

  Call(s::string_view name, s::vector<ASTNode*>&& arguments, FunType rtype, int label = kInvalidLabel)
    : ASTNode(label), name(name), arguments(s::move(arguments)), known(),
      rtype(rtype) {}
  ~Call() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take_all(out, arguments);
  }
};

// A constant as written, blanks dropped outside character text; it may have
// a kind suffix, which type gives (1_8, 1.0_K, .TRUE._4, (1.0_8,2.0)). That
// of a character constant (1_'A') is not kept.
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
  ~IndexList() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take_all(out, indexes);
  }
};

// first:last:step among the subscripts of an array: elements of a section
// (Fortran 90). What is omitted is nullptr.
struct Triplet : ASTNode {
  ASTNode* first;
  ASTNode* last;
  ASTNode* step;

  Triplet(
      ASTNode* first,
      ASTNode* last,
      ASTNode* step,
      int label = kInvalidLabel)
    : ASTNode(label), first(first), last(last), step(step) {}
  ~Triplet() override { delete_children(); }
  bool is_triplet() const override { return true; }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, first);
    take(out, last);
    take(out, step);
  }
};

// An array element or, with a Triplet among the indexes, an array section.
struct Indexing : ASTNode {
  Var* variable;
  IndexList* indexes;
  FunType rtype;
  // the variable is a PARAMETER, or there is an array constructor or a
  // PARAMETER that is an array in indexes
  bool constructs = false;
  bool constant = false;      // the variable is a PARAMETER

  Indexing(Var* variable, IndexList* indexes, FunType rtype, int label = kInvalidLabel)
    : ASTNode(label), variable(variable), indexes(indexes), rtype(rtype) {}
  ~Indexing() override { delete_children(); }
  bool indexes_constructor() const override { return constructs; }
  bool is_param_element() const override { return constant; }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, variable);
    take(out, indexes);
  }
};

// (/ items /) or [items], Fortran 90: an array with one dimension of their
// values and, for arrays among them, those of their elements; an ImpliedDo is
// a loop over its items. With a type, [REAL :: 1, 2], typed is set and the
// values are converted, else they have the type of the first one. length is
// that of [CHARACTER(expr) :: ...] if it is not constant, else nullptr.
struct ArrayConstructor : ASTNode {
  s::vector<ASTNode*> items;
  ASTNode* length = nullptr;
  FunType rtype;
  bool typed = false;

  ArrayConstructor() : rtype(TY::UNKNOWN) {}
  ~ArrayConstructor() override { delete_children(); }
  bool is_constructor() const override { return true; }
  void take_children(s::vector<ASTNode*>& out) override {
    take_all(out, items);
    take(out, length);
  }
};

// One entity of a type statement; sizes holds its Bound nodes, nullptr for
// a scalar. length is the INTEGER expression of a CHARACTER*(expr) length
// that is not constant (a dummy's or an automatic object's, evaluated on
// entry to the subprogram; type is then CHARACTER*(*)), else nullptr.
struct Decl : ASTNode {
  FunType type;
  s::string_view name;
  IndexList* sizes;
  ASTNode* length = nullptr;

  Decl(FunType type, s::string_view name, IndexList* sizes, int label = kInvalidLabel)
    : ASTNode(label), type(type), name(name), sizes(sizes) {}
  ~Decl() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, sizes);
    take(out, length);
  }
};

// Root of a parsed source file. Token string_views in the tree point into
// the source buffer, which must outlive the tree.
struct TransUnit : ASTNode {
  s::vector<ASTNode*> units;

  TransUnit() = default;
  ~TransUnit() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take_all(out, units);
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

// variable(first:last), of each element if target is an array section; target
// is a Var, an Indexing or a character
// constant Lit ('(I5)X'(1:4), Fortran 90, accepted by gfortran -std=legacy);
// first and last are nullptr when omitted.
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
  ~Substring() override { delete_children(); }
  bool indexes_constructor() const override {
    return target->indexes_constructor();
  }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, target);
    take(out, first);
    take(out, last);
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
  ~StmtFunc() override { delete_children(); }
  void take_children(s::vector<ASTNode*>& out) override {
    take(out, expr);
  }
};

} // namespace f77i

#endif // F77INTERPRET_PARSER_AST_H
