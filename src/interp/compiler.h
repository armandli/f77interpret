#ifndef F77INTERPRET_INTERP_COMPILER_H
#define F77INTERPRET_INTERP_COMPILER_H

#include <cstddef>
#include <cstdint>

#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <alias.h>
#include <ast.h>
#include <chunk.h>
#include <const_fold.h>
#include <exception.h>
#include <parser_util.h>
#include <source_map.h>
#include <symbol_table.h>

namespace f77i {

// Compiles the main program of a parsed file to bytecode (ADR-047). Every
// name is resolved to a cell of static storage, every conversion made
// explicit, every constant expression folded. What the interpreter does not
// support yet throws compile_error("line N: ... is not supported yet")
// before anything runs; declarations that nothing uses are ignored. Nested
// statements and expressions wait on explicit stacks, so no nesting depth
// overflows the call stack (ADR-045).
struct Compiler {
  // most bytes of static storage: offsets are one code word
  static constexpr s::uint64_t MAX_STORAGE = UINT32_MAX;

  explicit Compiler(const SourceMap* map = nullptr) : mMap(map) {}

  // The chunk keeps no reference to the tree. For one call only.
  Chunk compile(const TransUnit& file);

protected:
  // kind of expression task
  enum class EK : int {
    VISIT, CONVERT, BINARY, UNARY, DECIDE, LOGICAL, CONCAT, ELEMENT, SUBSTR,
  };
  // what is known of an operand: nothing, its value, or, of a CHARACTER
  // variable or part of one, its place in storage
  enum class OK : int { COMPUTED, CONSTANT, STORED };
  // kind of statement task
  enum class SK : int {
    BLOCK, BRANCH, LOOP_END, TERMINAL_COPY_END, ITEMS, IMPLIED_END, IO_END,
  };

  struct ExprTask {
    const ASTNode* node;
    FunType type;             // CONVERT: the type to convert to
    s::size_t count;          // CONCAT: the number of operands
    EK kind;
  };

  // An operand the code emitted since code leaves on the value stack.
  struct Operand {
    Constant value;           // STORED: text is the offset in storage
    FunType type;
    s::size_t code;           // Chunk::code and mDepth before it
    s::size_t depth;
    OK kind;
    bool hollerith;
  };

  struct StmtTask {
    const ASTNode* node;
    const s::vector<ASTNode*>* list;  // BLOCK, ITEMS
    s::size_t index;          // of the next statement, item or branch
    SK kind;
  };

  // An open DO, DO WHILE or implied DO.
  struct Loop {
    const s::vector<ASTNode*>* body;  // nullptr for an implied DO
    s::size_t exit;           // word to patch with the end, or of a DO WHILE
                              // with its condition
    s::size_t gotos;          // assigned GO TOs compiled before it
    // branches to a copy of a shared terminal (jump_to); lands is set also
    // for an assigned GO TO that may be one
    s::vector<s::size_t> landings;
    s::uint32_t start;        // of the body
    s::uint32_t cells;        // the hidden cells of a DO
    int terminal;
    int block;
    bool lands;
  };

  // A loop whose body, outside the loops in it, has branches to a terminal
  // statement it shares with them.
  struct Landing {
    s::vector<s::size_t> words;       // of the branches, to patch
    s::uint32_t next;         // where the loop's iteration ends
    int block;                // the loop's
  };

  // The open loops that end at one label, and what the copy of its
  // statement needs (ADR-047).
  struct Terminal {
    s::vector<s::size_t> loops;       // indexes into mLoops, innermost last
    s::vector<Landing> landings;
    const ASTNode* node = nullptr;    // the statement, once compiled
    s::size_t depth = 0;      // loops open at it
    int block = 0;            // around it
  };

  // The copy of a terminal statement being compiled.
  struct TerminalCopy {
    int label = kInvalidLabel;
    s::uint32_t start = 0;
    s::size_t skip = 0;       // word of the jump past the copy
    s::size_t depth = 0;      // loops open at the original, not at the copy
    int block = 0;            // around the original
  };

  // The jumps of an open IF: past a false condition and to its end.
  struct Branches {
    s::vector<s::size_t> ends;
    s::size_t next;
  };

  // A body statements may branch within: what is in it has a number in
  // [enter, exit).
  struct Block {
    int enter;
    int exit;
  };

  struct Cell {
    FunType type;             // of an element
    s::uint32_t offset;
    s::uint32_t array;        // index into Chunk::arrays, or SCALAR
  };
  static constexpr s::uint32_t SCALAR = UINT32_MAX;
  static constexpr s::uint32_t NO_CELLS = UINT32_MAX;

  struct ParamValue {
    Constant value;
    FunType type;
  };

  struct LabelDef {
    s::uint32_t target;
    int block;
  };
  struct LabelRef {
    s::size_t word;           // of the code to patch
    int label;
  };
  // an entry of Chunk::labels for the copy of a terminal statement
  struct LandingLabel {
    int label;
    s::uint32_t target;
    int block;
  };

  // where a variable is: at a fixed offset, or at one the code computes
  struct Place {
    FunType type;
    s::optional<s::uint32_t> offset;
  };

  template <typename T>
  using KeyMap = s::unordered_map<s::string, T, SymbolTable::KeyHash,
                                  s::equal_to<>>;

  [[noreturn]] void error(s::string_view message) const {
    throw compile_error(line_text(mMap, mLine) + ": " + s::string(message));
  }
  [[noreturn]] void unsupported(s::string_view what) const {
    error(s::string(what) + " is not supported yet");
  }

  // code
  void emit(
      Op op,
      s::initializer_list<s::uint32_t> operands = {},
      int pops = VARIES);
  void append_word(s::uint32_t word) {
    // offsets into the code are words themselves
    if (mChunk.code.size() >= UINT32_MAX) error("the program is too large");
    if (mChunk.lines.empty() or mChunk.lines.back().line != mLine)
      mChunk.lines.push_back(Chunk::LineRun{here(), mLine});
    mChunk.code.push_back(word);
  }
  s::uint32_t here() const {
    return static_cast<s::uint32_t>(mChunk.code.size());
  }
  // emits op, whose last operand is a jump target, and returns the index of
  // that word
  s::size_t emit_jump(Op op, s::initializer_list<s::uint32_t> before = {});
  void patch(s::size_t word) { mChunk.code[word] = here(); }
  // forgets the code from offset code on, whose operands left depth slots
  void truncate(s::size_t code, s::size_t depth) {
    mChunk.code.resize(code);
    while (not mChunk.lines.empty() and mChunk.lines.back().start >= code)
      mChunk.lines.pop_back();
    mDepth = depth;
  }
  void drop(const Operand& operand) { truncate(operand.code, operand.depth); }
  void emit_value(Slot value, Op op);
  void emit_constant(const Constant& value, FunType type);
  void emit_conversion(FunType from, FunType to);
  void emit_load(const Place& place);
  void emit_store(const Place& place);
  void free_temps() {
    if (mTemps) emit(Op::FREE_TEMPS);
    mTemps = false;
  }
  s::uint32_t add_text(s::string_view text);
  s::uint32_t add_name(s::string_view name) {
    auto [it, inserted] = mNames.try_emplace(
        s::string(name), static_cast<s::uint32_t>(mChunk.names.size()));
    if (inserted) mChunk.names.push_back(it->first);
    return it->second;
  }

  // storage
  void check_type(FunType type) const;
  s::uint32_t allocate(
      s::string_view name,
      FunType type,
      s::uint64_t size,
      s::uint64_t align);
  const Cell& cell(s::string_view name, FunType type);
  s::uint32_t add_array(
      s::string_view name,
      FunType type,
      const s::vector<ASTNode*>& dims);
  Int128 bound_value(const ASTNode* bound, s::string_view array);
  bool is_array(const ASTNode* node) const {
    auto* v = dynamic_cast<const Var*>(node);
    return v != nullptr and mSymbols->is_array(v->name);
  }

  // expressions
  Operand compile_expr(const ASTNode* node);
  // the same converted to type
  Operand compile_as(const ASTNode* node, FunType type) {
    mOperands.push_back(compile_expr(node));
    convert_top(type);
    return pop_operand();
  }
  void run_tasks(s::size_t base);
  void push_task(
      EK kind,
      const ASTNode* node,
      FunType type = FunType(TY::UNKNOWN),
      s::size_t count = 0)
  {
    mTasks.push_back(ExprTask{node, type, count, kind});
  }
  void push_visit_as(const ASTNode* node, FunType type) {
    push_task(EK::CONVERT, node, type);
    push_task(EK::VISIT, node);
  }
  Operand pop_operand() {
    Operand top = s::move(mOperands.back());
    mOperands.pop_back();
    return top;
  }
  void push_operand(FunType type, s::size_t code, s::size_t depth) {
    mOperands.push_back(Operand{{}, type, code, depth, OK::COMPUTED, false});
  }
  void push_constant(const Constant& value, FunType type) {
    mOperands.push_back(Operand{value, type, mChunk.code.size(), mDepth,
                                OK::CONSTANT, false});
    emit_constant(value, type);
  }
  void replace_constant(
      const Operand& first,
      const Constant& value,
      FunType type)
  {
    drop(first);
    push_constant(value, type);
  }
  void visit(const ASTNode* node);
  void visit_binary(const BinaryOp& node);
  void visit_concat(const BinaryOp& node);
  void visit_literal(const Lit& node);
  void visit_variable(const Var& node);
  void visit_substring(const Substring& node);
  void convert_top(FunType to);
  Constant hollerith_value(const Operand& operand, FunType to);
  static bool is_relational(BOP op) {
    return op >= BOP::EQ and op <= BOP::LE;
  }
  void finish_binary(const BinaryOp& node) {
    if (is_relational(node.op) or node.op == BOP::EQV or node.op == BOP::NEQV)
      finish_comparison(node);
    else
      finish_arithmetic(node, node.op == BOP::POW and
                                  node_type(node.right).type == TY::INTEGER and
                                  node.rtype.type != TY::INTEGER);
  }
  void finish_arithmetic(const BinaryOp& node, bool int_power);
  void finish_comparison(const BinaryOp& node);
  void finish_unary(const UnaryOp& node);
  void finish_logical(const BinaryOp& node);
  void finish_concat(s::size_t count);
  void finish_substring(const Substring& node);
  void push_subscripts(const Indexing& node) {
    const s::vector<ASTNode*>& indexes = node.indexes->indexes;
    for (s::size_t i = indexes.size(); i-- > 0;)
      push_visit_as(indexes[i], FunType(TY::INTEGER, 8));
  }
  Place element_place(const Indexing& node);
  void push_loaded(const Place& place, s::size_t code, s::size_t depth);
  Constant complex_constant(s::string_view text, s::size_t part);
  double complex_part(s::string_view text, s::size_t size);
  s::string constant_text(const Constant& value) const {
    return mChunk.text.substr(value.text, value.length);
  }
  void define_param(const Param& node);

  // statements
  void compile_body(const s::vector<ASTNode*>& body);
  void push_stmt(
      SK kind,
      const ASTNode* node,
      const s::vector<ASTNode*>* list = nullptr,
      s::size_t index = 0)
  {
    mWork.push_back(StmtTask{node, list, index, kind});
  }
  void statement(const ASTNode* node);
  void assign(const Assign& node);
  void branch(const If& node, s::size_t index);
  void open_do(
      const ASTNode* variable,
      const ASTNode* first,
      const ASTNode* last,
      const ASTNode* step,
      const s::vector<ASTNode*>* body,
      int terminal);
  // The condition is compiled after the body, one jump per iteration.
  void open_do_while(const DoWhile& node) {
    open_loop(&node.body.stmts, emit_jump(Op::JUMP), NO_CELLS, node.terminal);
    push_stmt(SK::LOOP_END, &node);
    push_stmt(SK::BLOCK, nullptr, &node.body.stmts);
  }
  void open_loop(
      const s::vector<ASTNode*>* body,
      s::size_t exit,
      s::uint32_t cells,
      int terminal);
  void loop_end(const ASTNode* node);
  void open_terminal_copy(int label, Terminal& terminal);
  void close_terminal_copy(Terminal& terminal);
  void emit_next(const ASTNode* variable);
  void close_loop();
  void jump_to(int label);
  void computed_goto(const ComputedGoto& node);
  void arith_if(const ArithIf& node);
  void assigned_goto(const Goto& node);
  void assign_label(const AssignLabel& node);
  void stop(const ASTNode* message, bool pause);
  void io_statement(const IoStmt& node);
  void output_unit(const IoStmt& node);
  void output_item(const ASTNode* item);
  void define_label(const ASTNode* node);
  void resolve_labels();
  int open_block() {
    mBlocks.push_back(Block{mClock++, INT32_MAX});
    return static_cast<int>(mBlocks.size()) - 1;
  }
  void close_block(int block) { mBlocks[block].exit = mClock++; }

private:
  const SourceMap* mMap;  // nullptr: no included lines
  const SymbolTable* mSymbols = nullptr;
  Chunk mChunk;
  KeyMap<Cell> mCells;
  KeyMap<s::optional<ParamValue>> mParams;  // nullopt: value not supported
  KeyMap<s::uint32_t> mNames;               // index into Chunk::names
  umap<Slot, s::uint32_t> mConstants;       // index into Chunk::constants
  s::vector<ExprTask> mTasks;
  s::vector<Operand> mOperands;
  s::vector<s::size_t> mDecisions;  // AND and OR targets to patch
  s::vector<StmtTask> mWork;
  s::vector<Loop> mLoops;
  s::vector<Branches> mBranches;    // open IFs
  s::vector<Block> mBlocks;
  s::vector<int> mOpenBlocks;       // innermost last
  umap<int, Terminal> mTerminals;   // by label
  TerminalCopy mCopy;
  // hidden cells of the DO loops by nesting depth: loops at the same depth
  // are never active together
  s::vector<s::uint32_t> mLoopCells;       // or NO_CELLS
  umap<int, LabelDef> mLabels;
  s::vector<LabelRef> mLabelRefs;
  s::vector<LandingLabel> mLandingLabels;
  s::size_t mAssignedGotos = 0;     // compiled so far
  s::vector<int> mAssignedLabels;
  s::size_t mDepth = 0;             // value stack slots in use
  // which loop's branch a terminal copy serves; one cell for all of them
  s::uint32_t mReturnCell = NO_CELLS;
  int mLine = 0;                    // of the statement being compiled
  int mClock = 0;                   // next Block::enter or Block::exit
  bool mTemps = false;              // the statement makes temporary strings
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_COMPILER_H
