#ifndef F77INTERPRET_INTERP_COMPILER_H
#define F77INTERPRET_INTERP_COMPILER_H

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <array>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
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

// Compiles the main program of a parsed file, and the units it may reach by
// references, to bytecode (ADR-047, ADR-048). Every name is resolved to a
// cell of static storage or a Ref, every conversion made explicit, every
// constant expression folded. What the interpreter does not support yet
// throws compile_error("line N: ... is not supported yet") before anything
// runs; declarations that nothing uses are ignored. Nested statements and
// expressions wait on explicit stacks, so no nesting depth overflows the call
// stack (ADR-045).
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
    ARGUMENT, ARG_ELEMENT, ARG_SUBSTR, REF_TEXT, ARG_VALUE, CALL,
    CALL_FUNCTION,
  };
  // what is known of an operand: nothing, its value, or, of a CHARACTER
  // variable or part of one, its place in storage
  enum class OK : int { COMPUTED, CONSTANT, STORED };
  // where a variable is: at a fixed offset, at an address the code computes,
  // or what a ref stands for
  enum class PK : int { FIXED, COMPUTED, REF };
  // what is done on entry to a unit: SET_LENGTH; SHAPE or BIND; ALLOCATE
  enum class EN : int { LENGTH, ARRAY, TEXT };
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
    // the variable the DO instructions step for one that is a dummy, which
    // is set to it; else NO_CELLS
    s::uint32_t shadow;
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
    s::uint32_t offset;       // unless it has a ref
    s::uint32_t array;        // index into Chunk::arrays, or SCALAR
    s::uint32_t ref;          // or NO_REF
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

  struct Place {
    FunType type;
    PK kind;
    s::uint32_t offset;       // FIXED
    s::uint32_t ref;          // REF; else that of the length if type.varlen
  };

  // the procedure a reference or CALL names
  struct Callee {
    bool dummy;
    s::uint32_t index;        // into Chunk::refs of a dummy, else units
  };

  template <typename T>
  using KeyMap = s::unordered_map<s::string, T, SymbolTable::KeyHash,
                                  s::equal_to<>>;

  // A unit that may be called.
  struct Source {
    const ASTNode* node;
    const CmpStmt* body;
    const SymbolTable* symbols;
    const s::vector<s::string_view>* parameters;  // nullptr: main program
    const Function* function;                     // nullptr: no function
  };

  // What the code on entry to the unit does for one name, after the step at
  // index after, if any, and those of the names in its expressions.
  struct EntryStep {
    static constexpr s::size_t NONE = SIZE_MAX;

    s::string_view name;
    const ASTNode* length;    // LENGTH: nullptr for the constant one of type
    FunType type;
    s::size_t after;
    s::uint32_t index;        // of the array, or the ref
    int line;
    EN kind;
    bool open = false;        // its names are being looked at
    bool done = false;
  };

  // Where a name's declaration is, and the length it gives (Decl::length).
  struct Declaration {
    const ASTNode* length;
    int line;
  };

  struct StmtFunction {
    const StmtFunc* node;
    s::vector<Cell> params;
    s::uint32_t index;        // into Chunk::functions, NO_REF until used
  };

  // What is known of the unit being compiled.
  struct UnitState {
    const SymbolTable* symbols = nullptr;
    Source source{};
    s::size_t index = 0;              // into Chunk::units
    KeyMap<Cell> cells;
    KeyMap<s::optional<ParamValue>> params;   // nullopt: value not supported
    KeyMap<s::uint32_t> refs;   // of the dummies and a CHARACTER result
    KeyMap<Declaration> declarations;
    // length expressions of IMPLICIT by first letter
    s::array<const ASTNode*, 26> implicit_lengths{};
    KeyMap<StmtFunction> functions;
    s::vector<StmtFunction*> used_functions;  // in order of first use
    // pairs of a used function and one its expression refers to, as indexes
    // into Chunk::functions
    s::vector<s::pair<s::uint32_t, s::uint32_t>> references;
    KeyMap<s::uint32_t> length_refs;
    s::vector<EntryStep> steps;
    KeyMap<s::size_t> last_steps;     // of a name, index into steps
    // cells for the values of argument expressions: those of a call in the
    // arguments of another are after the other's
    s::vector<s::uint32_t> arg_cells;
    s::size_t args = 0;               // of them in use
    umap<int, Terminal> terminals;    // by label
    // hidden cells of the DO loops by nesting depth: loops at the same depth
    // are never active together
    s::vector<s::uint32_t> loop_cells;        // or NO_CELLS
    umap<int, LabelDef> labels;
    s::vector<LabelRef> label_refs;
    s::vector<LandingLabel> landing_labels;
    s::size_t assigned_gotos = 0;     // compiled so far
    s::vector<int> assigned_labels;
    // which loop's branch a terminal copy serves; one cell for all of them
    s::uint32_t return_cell = NO_CELLS;
  };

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
  void push_slots(s::size_t count) {
    mDepth += count;
    mMaxDepth = s::max(mMaxDepth, mDepth);
  }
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
  void emit_length(s::string_view name, FunType type);
  // the one of ops for how place is found
  void emit_at(const Op (&ops)[3], const Place& place) {
    if (place.kind == PK::COMPUTED) return emit(ops[1]);
    if (place.kind == PK::REF) return emit(ops[2], {place.ref});
    emit(ops[0], {place.offset});
  }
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

  // units and what is done on entry (compiler_call.cpp)
  void collect_units(const TransUnit& file);
  s::uint32_t add_unit(const Source& source);
  s::uint32_t unit_index(s::string_view name);
  void compile_unit(s::size_t index);
  void read_declarations(const CmpStmt& body);
  Declaration declaration(s::string_view name) const;
  s::uint32_t add_ref(s::string_view name) {
    if (mChunk.refs.size() >= NO_REF) error("too many dummy arguments");
    mChunk.refs.push_back(SymbolTable::key(name));
    return static_cast<s::uint32_t>(mChunk.refs.size() - 1);
  }
  s::uint32_t length_ref(s::string_view name, FunType type);
  void add_step(EN kind, s::string_view name, FunType type, s::uint32_t index);
  s::uint32_t compile_entry(s::uint32_t body);
  void order_step(s::size_t index);
  void push_step_names(const EntryStep& step, s::vector<s::size_t>& out);
  void compile_step(const EntryStep& step);

  // calls
  s::optional<s::reference_wrapper<StmtFunction>> stmt_function(
      s::string_view name);
  void compile_functions();
  void check_recursion(s::uint32_t first);
  Callee callee(const Call& node);
  void visit_call(const Call& node);
  void finish_call(const Call& node);
  void visit_function(const Call& node, StmtFunction& function);
  void finish_function(const Call& node);
  void argument(const ASTNode* node);
  void variable_argument(const Var& node);
  void cell_argument(const Cell& cell);
  void element_argument(const Indexing& node);
  void substring_argument(const Substring& node);
  void value_argument();
  void call_statement(const Call& node) {
    compile_expr(&node);
    free_temps();
  }
  void return_statement(const Return& node) {
    if (node.expr != nullptr) unsupported("an alternate RETURN");
    // a main program's RETURN is its END (gfortran)
    emit(mUnit.source.parameters == nullptr ? Op::HALT : Op::RETURN);
  }

  // storage
  void check_type(FunType type) const;
  s::uint32_t allocate(
      s::string_view name,
      FunType type,
      s::uint64_t size,
      s::uint64_t align);
  bool is_function_dummy(s::string_view name) const {
    return not mFunctionCells.empty() and
           mFunctionCells.contains(SymbolTable::key(name));
  }
  const Cell& cell(s::string_view name, FunType type);
  Cell new_cell(s::string_view name, FunType type);
  Place place(const Cell& cell) const {
    return Place{cell.type, cell.ref == NO_REF ? PK::FIXED : PK::REF,
                 cell.offset, cell.ref};
  }
  s::uint32_t add_array(
      s::string_view name,
      FunType type,
      const s::vector<ASTNode*>& dims,
      s::uint32_t ref);
  s::uint32_t add_ref_array(ArrayDesc desc, const s::vector<ASTNode*>& dims);
  bool is_constant(const ASTNode* bound) const;
  Int128 bound_value(const ASTNode* bound, s::string_view array);
  bool is_array(const ASTNode* node) const {
    auto* v = dynamic_cast<const Var*>(node);
    return v != nullptr and mUnit.symbols->is_array(v->name);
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
  // gfortran pads a Hollerith constant to whole words, with 1 to 4 blanks
  void pad_hollerith(const Operand& operand);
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
  void push_bounds(const Substring& node) {
    FunType index(TY::INTEGER, 8);
    if (node.last != nullptr) push_visit_as(node.last, index);
    if (node.first != nullptr) push_visit_as(node.first, index);
  }
  // drops the operands of the bounds, which are SUBSTR's first operand
  s::uint32_t pop_bounds(const Substring& node) {
    if (node.first != nullptr) pop_operand();
    if (node.last != nullptr) pop_operand();
    return (node.first != nullptr ? SUBSTR_FIRST : 0) |
           (node.last != nullptr ? SUBSTR_LAST : 0);
  }
  s::uint32_t substring_name(const Substring& node);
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
  void emit_shadow(const Var& variable);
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
  Chunk mChunk;
  UnitState mUnit;
  // FUNCTIONs and SUBROUTINEs of the file, index into Chunk::units once used
  KeyMap<s::pair<Source, s::optional<s::uint32_t>>> mProcedures;
  s::vector<Source> mSources;       // of Chunk::units
  // the dummies of the statement function being compiled
  KeyMap<Cell> mFunctionCells;
  const StmtFunction* mFunction = nullptr;
  s::string mUnitPrefix;    // of names in the listing: "S." in unit S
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
  TerminalCopy mCopy;
  s::size_t mDepth = 0;             // value stack slots in use by the unit
  s::size_t mMaxDepth = 0;
  s::size_t mCallEnd = 0;           // end of the last call's code
  int mLine = 0;                    // of the statement being compiled
  int mClock = 0;                   // next Block::enter or Block::exit
  bool mTemps = false;              // the statement makes temporary strings
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_COMPILER_H
