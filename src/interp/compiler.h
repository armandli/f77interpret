#ifndef F77INTERPRET_INTERP_COMPILER_H
#define F77INTERPRET_INTERP_COMPILER_H

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <array>
#include <functional>
#include <initializer_list>
#include <optional>
#include <span>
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
#include <intrinsics.h>
#include <parser_util.h>
#include <source_map.h>
#include <symbol_table.h>
#include <typing.h>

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
    CALL_FUNCTION, FUNCTION, EXTREME, REF_FUNCTION, DEFAULT, BOZ, COMPLEX,
    BOUND, TRANSFER,
  };
  // what is known of an operand: nothing, its value, or, of a CHARACTER
  // variable or part of one, its place in storage
  enum class OK : int { COMPUTED, CONSTANT, STORED };
  // where a variable is: at a fixed offset, at an address the code computes,
  // or what a ref stands for
  enum class PK : int { FIXED, COMPUTED, REF };
  // what is done on entry to a unit: SET_LENGTH; SHAPE or BIND; ALLOCATE
  enum class EN : int { LENGTH, ARRAY, TEXT };
  // a step of a DATA list: the start or the end of an implied DO, a whole
  // array, or a variable, element or substring
  enum class DK : int { LOOP, NEXT, ARRAY, ELEMENT };
  // a CHARACTER variable or another one of a unit that runs, or a CHARACTER
  // element that DATA gives a value only in part
  enum class EG : int { TEXT, OTHER, PARTIAL };
  // an operation of an IndexOp
  enum class IK : int { CONSTANT, LOOP, NEGATE, ADD, SUB, MUL, DIV, POW };
  // kind of statement task
  enum class SK : int {
    BLOCK, BRANCH, LOOP_END, TERMINAL_COPY_END, ITEMS, IMPLIED_END, IO_END,
  };

  struct ExprTask {
    const ASTNode* node;
    // CONVERT: the type to convert to; of intrinsic functions that of the
    // value or, for DEFAULT and BOZ, of the argument
    FunType type;
    s::size_t count;          // CONCAT, FUNCTION: the number of operands;
                              // DEFAULT: the value; BOUND: BOUND_*
    EK kind;
    IF function;              // FUNCTION, EXTREME, REF_FUNCTION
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
    s::size_t index;          // of the next statement, item or branch; for
                              // IMPLIED_END a word to patch with the end, or 0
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
    s::uint32_t extent;       // bytes from there to the end of the variable
                              // or array, or of its COMMON block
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

  // A unit of the file.
  struct Source {
    const ASTNode* node;
    const CmpStmt* body;
    const SymbolTable* symbols;
    // nullptr: a main program or BLOCK DATA
    const s::vector<s::string_view>* parameters;
    const Function* function;                     // nullptr: no function
    s::string_view name;      // empty for a main program
    bool commons;             // it has COMMON statements
    int line;                 // of an intrinsic function that is passed,
                              // which has no node: where first
  };

  // Values DATA gives to one variable: count copies of bytes, each stride
  // bytes after the one before.
  struct Run {
    bool same_data(const Run& other) const {
      return offset == other.offset and count == other.count and
             stride == other.stride and type == other.type and
             bytes == other.bytes;
    }

    s::string bytes;
    s::uint32_t offset;
    s::uint32_t count;
    s::uint32_t stride;
    s::uint32_t element;      // bytes of a value
    s::uint32_t repeated;     // equal values at the end of bytes
    s::uint32_t area;         // or NO_AREA
    TY type;
    int line;
    bool fresh;               // nothing had a value where it begins or
                              // after that before it
    bool redundant;           // zeros where the storage is zero already
  };

  // Where a range of a block begins (change 1) or ends (-1) that decides
  // whether its bytes start as blanks.
  struct Edge {
    s::uint32_t offset;
    int change;
    EG kind;
  };

  // Storage that several names share: a COMMON block, one for all units. (An
  // EQUIVALENCE group will be one of its unit, or a part of a block.)
  struct Area {
    s::string name;           // "/B/"
    s::uint64_t size;         // the largest of all units
    s::uint32_t offset;       // NO_CELLS until a unit that runs uses it
    s::vector<Run> runs;      // its initial data
    s::vector<Edge> edges;
  };
  static constexpr s::uint32_t NO_AREA = UINT32_MAX;

  // the place of a name in an area
  struct Member {
    s::uint32_t area;
    s::uint32_t offset;
  };

  // A step of the INTEGER expressions in a DATA list, in postfix order.
  struct IndexOp {
    s::int64_t value;         // CONSTANT; LOOP: the number of open implied
                              // DOs outside the one whose variable it is
    IK kind;
  };

  // what DATA has written of a variable
  struct Written {
    s::size_t last = SIZE_MAX;        // its last run
    s::uint64_t end = 0;      // after the last byte that is not redundant
    s::uint32_t area = NO_AREA;
  };

  struct DataItem {
    const ASTNode* node;
    Cell cell;
    Written* written;         // nullptr: nothing needs the variable
    s::uint64_t count;        // ARRAY: of elements
    // index of its expressions in DataList::ends: first, last and step of a
    // LOOP, the subscripts of an ELEMENT and then its substring bounds
    s::uint32_t index;
    s::uint32_t link;         // of a LOOP its NEXT and the other way round
    DK kind;
  };

  struct DataLoop {
    s::int64_t value;         // of its variable
    s::int64_t step;
    s::uint64_t left;         // trips after this one
  };

  // One nlist/clist/ of a DATA statement while its values are assigned.
  struct DataList {
    s::vector<DataItem> items;
    s::vector<IndexOp> ops;
    s::vector<s::size_t> ends;        // of the expressions, in ops
    s::vector<DataLoop> loops;
    // while the list is read, the variables and items of the implied DOs
    // around the next item
    s::vector<s::pair<s::string_view, s::uint32_t>> open;
    s::vector<s::int64_t> stack;
    const s::vector<ASTNode*>* values = nullptr;
    s::size_t next = 0;       // of values
    s::size_t text = 0;       // size of Chunk::text without the values
    // the value in use, how often it is still to be assigned, and its bytes
    // as a value of type type
    const ASTNode* value = nullptr;
    s::uint64_t left = 0;
    s::string bytes;
    FunType type{TY::UNKNOWN};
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
    // the names in COMMON and the unit's own size of its blocks, once needed
    KeyMap<Member> members;
    umap<s::uint32_t, s::uint64_t> area_sizes;        // by index into mAreas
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
    umap<int, const Format*> format_nodes;    // by label
    umap<int, s::uint32_t> formats;   // index into Chunk::formats by label
    // which loop's branch a terminal copy serves; one cell for all of them
    s::uint32_t return_cell = NO_CELLS;
    bool laid_out = false;            // members and area_sizes are set
    bool runs = false;                // its code is compiled
    bool assigned_formats = false;    // it uses formats by assigned labels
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
  void open_unit(const Source& source);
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
    if (not intrinsic_call(node)) compile_expr(&node);
    free_temps();
  }
  void return_statement(const Return& node) {
    if (node.expr != nullptr) unsupported("an alternate RETURN");
    // a main program's RETURN is its END (gfortran)
    emit(mUnit.source.parameters == nullptr ? Op::HALT : Op::RETURN);
  }

  // storage
  void check_type(FunType type) const;
  static s::uint64_t alignment(FunType type) {
    if (type.type == TY::CHARACTER) return 1;
    if (type.type == TY::UNKNOWN) return 8;
    return type.type == TY::COMPLEX ? type.size / 2 : type.size;
  }
  s::uint32_t allocate(s::string_view name, FunType type, s::uint64_t size);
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
  s::uint32_t add_array(ArrayDesc desc) {
    mChunk.arrays.push_back(s::move(desc));
    return static_cast<s::uint32_t>(mChunk.arrays.size() - 1);
  }
  ArrayDesc array_shape(
      s::string_view name,
      FunType type,
      const s::vector<ASTNode*>& dims);
  ArrayDesc ref_array(
      s::string_view name,
      FunType type,
      const s::vector<ASTNode*>& dims,
      s::uint32_t ref);
  void place_inquired(s::string_view name);
  bool is_constant(const ASTNode* bound) const;
  Int128 bound_value(const ASTNode* bound, s::string_view array);
  bool is_array(const ASTNode* node) const {
    auto* v = dynamic_cast<const Var*>(node);
    return v != nullptr and mUnit.symbols->is_array(v->name);
  }

  // intrinsic functions and subroutines (compiler_intrinsic.cpp)
  s::optional<s::reference_wrapper<const IntrinsicInfo>> intrinsic(
      s::string_view name) const;
  // the type of an expression, also of one the parser left UNKNOWN
  FunType type_of(const ASTNode* node) {
    FunType type = node_type(node);
    return type.type == TY::UNKNOWN and node != nullptr ? unknown_type(node)
                                                        : type;
  }
  FunType unknown_type(const ASTNode* node);
  FunType own_type(const ASTNode* node);
  // checks of types (compiler_check.cpp)
  FunType declared_type(const ASTNode* node);
  void require(
      const ASTNode* node,
      s::initializer_list<TY> types,
      s::string_view what);
  void check_operands(BOP op, FunType left, FunType right) const;
  void check_operand(const UnaryOp& node);
  static s::string argument_error(
      s::string_view name,
      const IntrinsicInfo& info,
      s::span<const FunType> types);
  void check_arguments(const Call& node, const IntrinsicInfo& info);
  void check_dummy(const Call& node, s::size_t i, FunType dummy);
  void visit_intrinsic(const Call& node, const IntrinsicInfo& info);
  void push_argument(const ASTNode* node, FunType type);
  void boz_argument(const Lit& node, FunType type);
  void finish_native(IF f, s::size_t count, FunType result);
  void finish_extreme(IF f, const ASTNode* first, FunType type);
  s::optional<Constant> fold_native(
      const Native& native,
      s::span<const Operand> args,
      FunType result);
  static s::size_t slot_count(FunType type) {
    return type.type == TY::CHARACTER or type.size == 16 ? 2 : 1;
  }
  s::pair<Slot, Slot> constant_slots(const Constant& value, FunType type) const;
  Constant slot_constant(const Slot* at, FunType type);
  void finish_complex(FunType type);
  void finish_ref_function(IF f, FunType result);
  void visit_inquiry(s::string_view name, const ASTNode* node, FunType result);
  void visit_len(const ASTNode* node, FunType result);
  void visit_sizeof(const Call& node, FunType result);
  void visit_bound(IF f, const Call& node, s::size_t count, FunType result);
  s::uint32_t whole_array(const Call& node, s::size_t i);
  void finish_bound(const Call& node, s::uint32_t what);
  void visit_reduction(
      IF f,
      const Call& node,
      s::size_t count,
      FunType result);
  void visit_transfer(const Call& node, s::size_t count, FunType result);
  void finish_transfer(FunType type);
  bool intrinsic_call(const Call& node);
  void subroutine_argument(const Call& node, s::size_t i, FunType type);
  void store_result(const Call& node, s::size_t i, FunType type);
  s::uint32_t intrinsic_unit(s::string_view name, const IntrinsicInfo& info);
  static s::vector<FunType> passed_types(
      s::string_view name,
      const IntrinsicInfo& info);
  void compile_intrinsic_unit(s::size_t index);

  // COMMON and DATA (compiler_data.cpp)
  void measure_areas();
  void lay_out_commons();
  void lay_out_common(const Common& node);
  s::optional<Member> common_member(s::string_view name);
  s::uint32_t area_offset(s::uint32_t index);
  void initialize_unit();
  void initialize_others();
  bool initializes_common(const s::vector<const Data*>& lists);
  static s::vector<const Data*> data_lists(const CmpStmt& body);
  void initialize(const Data& node);
  void open_list(const Data& node);
  void add_item(const ASTNode* node);
  void add_index(const ASTNode* node, s::int64_t missing);
  IndexOp index_leaf(const ASTNode* node);
  s::int64_t index_value(s::size_t index);
  bool enter_loop(const DataItem& item, s::size_t at);
  void assign_element(const DataItem& item);
  void assign(
      const DataItem& item,
      s::uint64_t offset,
      FunType type,
      s::uint64_t count);
  bool next_value();
  void convert_value(FunType type);
  Operand data_value(const ASTNode* node);
  Constant in_range(const Operand& operand, FunType type) const;
  void blank_element(
      const DataItem& item,
      s::uint64_t offset,
      s::uint64_t size);
  void add_values(Written& written, s::uint64_t offset, s::uint64_t count);
  void count_record(s::uint64_t size, s::uint64_t records = 1);
  void keep_runs();
  void store_run(const Run& run);
  s::vector<s::pair<s::uint32_t, s::uint32_t>> store_blanks(Area& area);
  void store_areas();

  // expressions
  Operand compile_expr(const ASTNode* node);
  // the same converted to type
  Operand compile_as(const ASTNode* node, FunType type) {
    mOperands.push_back(compile_expr(node));
    convert_top(type);
    return pop_operand();
  }
  void condition(const ASTNode* node) {
    require(node, {TY::LOGICAL}, "a condition");
    compile_expr(node);
  }
  void run_tasks(s::size_t base);
  void push_task(
      EK kind,
      const ASTNode* node,
      FunType type = FunType(TY::UNKNOWN),
      s::size_t count = 0)
  {
    mTasks.push_back(ExprTask{node, type, count, kind, IF::CONVERT});
  }
  void push_function(EK kind, IF f, FunType type, s::size_t count = 0) {
    mTasks.push_back(ExprTask{nullptr, type, count, kind, f});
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
  Operand literal(const Lit& node);
  void visit_literal(const Lit& node) {
    if (is_boz(&node)) unsupported("a BOZ constant");
    Operand value = literal(node);
    push_constant(value.value, value.type);
    mOperands.back().hollerith = value.hollerith;
  }
  const ParamValue& param_value(s::string_view name) const;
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
                                  type_of(node.right).type == TY::INTEGER and
                                  type_of(&node).type != TY::INTEGER);
  }
  void finish_arithmetic(const BinaryOp& node, bool int_power);
  void finish_comparison(const BinaryOp& node);
  void finish_unary(const UnaryOp& node);
  void finish_logical(const BinaryOp& node);
  void finish_concat(s::size_t count);
  void finish_substring(const Substring& node);
  void push_bounds(const Substring& node) {
    FunType index(TY::INTEGER, 8);
    require(node.first, {TY::INTEGER}, "substring start index");
    require(node.last, {TY::INTEGER}, "substring end index");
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
    for (s::size_t i = indexes.size(); i-- > 0;) {
      require(indexes[i], {TY::INTEGER, TY::REAL, TY::DOUBLE}, "a subscript");
      push_visit_as(indexes[i], FunType(TY::INTEGER, 8));
    }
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
  void store(const ASTNode* variable, FunType type);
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
  // I/O (compiler_io.cpp)
  void io_statement(const IoStmt& node);
  void file_statement(const IoStmt& node, Op op);
  void check_spec(IOS kind, const Constant& value) const;
  static s::uint32_t handled_errors(const IoStmt& node);
  bool push_iostat(const IoStmt& node);
  void emit_iostat(const IoStmt& node);
  bool io_unit(const ASTNode* unit, int standard);
  void io_format(const IoStmt& node, const IoSpec& spec);
  void io_item(const IoStmt& node, const ASTNode* item);
  void input_item(const ASTNode* item);
  void output_item(const ASTNode* item);
  void io_end(const IoStmt& node);
  // the jumps to the labels of ERR= and END=
  void error_jumps(const IoStmt& node);
  void compile_ref(const ASTNode* variable);
  s::uint32_t array_index(const ASTNode& array);
  s::uint32_t format_index(int label);
  void resolve_formats();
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
  s::vector<Source> mFile;          // all units of the file
  // FUNCTIONs and SUBROUTINEs of the file, index into Chunk::units once used
  KeyMap<s::pair<Source, s::optional<s::uint32_t>>> mProcedures;
  KeyMap<s::uint32_t> mAreaNames;           // index into mAreas
  s::vector<Area> mAreas;
  DataList mData;
  s::vector<Run> mRuns;             // of the unit
  umap<s::uint32_t, Written> mWritten;      // by offset of the variable
  // of the program's DATA so far
  s::uint64_t mDataSteps = 0;       // of implied DOs
  s::uint64_t mRecords = 0;
  s::uint64_t mDataBytes = 0;       // of their patterns
  s::vector<Source> mSources;       // of Chunk::units
  KeyMap<s::uint32_t> mIntrinsicUnits;      // index into Chunk::units
  umap<const ASTNode*, FunType> mTypes;     // of those the parser left UNKNOWN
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
  s::uint32_t mTransferCell = NO_CELLS;
  bool mTemps = false;              // the statement makes temporary strings
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_COMPILER_H
