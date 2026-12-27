#ifndef F77INTERPRET_INTERP_COMPILER_H
#define F77INTERPRET_INTERP_COMPILER_H

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <array>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <alias.h>
#include <ast.h>
#include <chunk.h>
#include <const_fold.h>
#include <constant_value.h>
#include <exact.h>
#include <exception.h>
#include <intrinsics.h>
#include <parser_util.h>
#include <source_map.h>
#include <storage_layout.h>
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
  // most trips of loops in the constant subscripts of a statement for
  // check_vector_target
  static constexpr s::uint64_t MAX_CHECK_TRIPS = 65536;

  explicit Compiler(const SourceMap* map = nullptr) : mMap(map) {}

  // The chunk keeps no reference to the tree. For one call only.
  Chunk compile(const TransUnit& file);

  // An interactive session (ADR-057), instead of compile(): its blocks add to
  // one chunk, whose program may use storage bytes. All nodes stay as they
  // are until the compiler is gone, but for those of a block that throws,
  // which leaves everything as it was.
  void begin_session(s::uint64_t storage);
  const Chunk& chunk() const { return mChunk; }
  // The units of a block, compiled when they are first reached from main, the
  // session's main program.
  void define_units(
      const s::vector<const ASTNode*>& units,
      const Prog& main);
  // Compiles the statements of main that the last call has not seen, and
  // returns where their code starts. Those before the first executable one
  // are only checked, without a result, and compiled with it.
  s::optional<s::uint32_t> compile_block(const Prog& main);
  // The last block failed when it ran: the statements before it go on with
  // the block after it.
  void pass_over();

  // f77i::constant_value
  static s::optional<ConstantValue> constant_value(
      const ASTNode& node,
      const ConstantEnv& env);
  // f77i::constant_array; trips: VMOptions::trips
  static s::optional<ConstantArray> constant_array(
      const ASTNode& node,
      const ConstantEnv& env,
      FunType type,
      s::uint64_t* trips = nullptr);

protected:
  // thrown where the value of a constant expression needs one that is none
  struct not_constant {};
  // thrown where the first procedure becomes the handler of a signal: what
  // was compiled lacks the polls
  struct needs_polls {};
  Chunk compile_file(const TransUnit& file);
  // What the compilers for one constant expression share: that for the
  // expression, those for constants its shapes depend on.
  struct Evaluation {
    // most of them that wait for each other
    static constexpr int MAX_DEPTH = 16;

    const ConstantEnv& env;
    // the INTEGER values of such nodes; nullopt for what is no constant
    umap<const ASTNode*, s::optional<s::vector<s::int64_t>>> values{};
    // those that the code of all of them may still run (VMOptions::trips)
    s::uint64_t* trips = nullptr;
    int depth = 0;
  };

  // for constant_value: only the values of constants are there
  explicit Compiler(Evaluation& evaluation);

  // kind of expression task
  enum class EK : int {
    VISIT, CONVERT, BINARY, UNARY, DECIDE, LOGICAL, CONCAT, ELEMENT, SUBSTR,
    ARGUMENT, ARG_ELEMENT, ARG_SUBSTR, REF_TEXT, ARG_VALUE, HANDLER, CALL,
    CALL_FUNCTION, FUNCTION, EXTREME, REF_FUNCTION, TARGET, DEFAULT, BOZ,
    COMPLEX, BOUND, TRANSFER, RANGE,
    // array expressions (compiler_array.cpp): the statement's code makes the
    // values of a temporary array; the operand is a value the elements share,
    // or a mask that is a scalar; the loop over the elements begins; the
    // operand is an element of a mask, FINDLOC's comparison, a value to store
    MAKE_ARRAY, SHARED, WHEN, LOOP, SELECT, EQUAL, STORE,
    // an array as an operand of a native, or as an actual argument
    ARRAY_DATA, ARRAY_REF, REDUCE,
    // the bytes of all elements of an array as a text, the length of them if
    // they are texts
    ARRAY_TEXT, ARRAY_LENGTH,
    // the value of a function that is an array (compiler_product.cpp): first
    // its arguments, then itself; there is no operand for it
    PRODUCE, PRODUCED,
    // array sections (compiler_section.cpp): the operands are the bounds and
    // strides, or the rest; the elements one after the other in memory, in a
    // copy in any case if the type is not VOID, and back
    SECTION, SECTION_AT, GATHER, SCATTER,
    // array constructors (compiler_constructor.cpp): one begins, the operand
    // being its length if that is not constant; an item, whose value is the
    // operand or an array; it ends. The operands are the first and last value
    // and the step of an implied DO, whose items follow; its loop ends.
    BUILD, ITEM, APPEND, APPEND_ARRAY, BUILT, TRIPS, NEXT_TRIP,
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
  enum class IK : int { CONSTANT, LOOP, CALL, NEGATE, ADD, SUB, MUL, DIV,
                         POW };
  // kind of statement task
  enum class SK : int {
    BLOCK, BRANCH, LOOP_END, TERMINAL_COPY_END, ITEMS, IMPLIED_END, IO_END,
  };

  struct ExprTask {
    const ASTNode* node;
    // CONVERT: the type to convert to; of intrinsic functions that of the
    // value or, for DEFAULT and BOZ, of the argument
    FunType type;
    s::size_t count;          // CONCAT, FUNCTION, REF_FUNCTION: the number of
                              // operands; DEFAULT: the value; BOUND: BOUND_*;
                              // TARGET: see Target; REDUCE: the index of the
                              // native; MAKE_ARRAY, ARRAY_* and
                              // APPEND_ARRAY: that of the array
    EK kind;
    IF function;              // FUNCTION, EXTREME, REF_FUNCTION, REDUCE;
                              // MAKE_ARRAY: the one that node refers to and
                              // whose argument is wanted, or CONVERT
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

  // An expression with a value for each element of its arrays (ADR-059):
  // first what is the same for all elements is computed, then a loop computes
  // the values one after the other.
  struct Elements {
    const ASTNode* values;
    const ASTNode* wanted = nullptr;  // of FINDLOC: compared with values
    const ASTNode* mask = nullptr;    // an array; of the elements it is
                                      // .FALSE. for values are not computed
    FunType type{TY::UNKNOWN};        // of what is stored
    const ASTNode* section = nullptr; // the target, if it is one
    s::uint32_t target = NO_ARRAY;    // none: the loop's body uses the values
    s::uint32_t flags = NO_ARRAY;     // a temporary array with the mask's
                                      // values, made before the loop
    bool packed = false;      // the target gets the selected values only
    bool active = false;      // the code is in the loop
    bool temps = false;       // mTemps outside it
    s::vector<s::uint32_t> arrays{};  // that have a cursor
    // for each dimension one of them with constant bounds, if there is one
    s::vector<s::uint32_t> shape{};
    umap<s::uint32_t, s::uint32_t> cursors{};         // cells by array
    // CONSTANT, or STORED in the cell at value.text
    umap<const ASTNode*, Operand> shared{};
    s::size_t args = 0;       // UnitState::args outside it
    s::size_t unless = 0;     // words of jumps to patch: past everything,
    s::size_t exit = 0;       // past the loop, past one element
    s::size_t skip = 0;
    s::uint32_t cells = NO_CELLS;
    s::uint32_t start = 0;    // of the body
  };

  // An array constructor whose items are being compiled (ADR-063).
  struct Build {
    const ArrayConstructor* node;
    s::uint32_t array;        // the temporary one that gets them
  };

  // the hidden cells of an implied DO in one, by their offsets
  struct TripCells {
    static constexpr s::uint32_t COUNT = 8;   // after the variable; and step
    static constexpr s::uint32_t MARK = 24;   // block, bytes used, extent
    static constexpr s::uint32_t SIZE = 48;
  };

  // A reference to an intrinsic function whose value may be an array
  // (ADR-060), an array section (ADR-061) or an array constructor (ADR-063).
  struct Product {
    s::uint32_t array = NO_ARRAY;     // a temporary one, or that of the
                                      // section; none for a scalar
    // the operands of PRODUCE, for the code compiled last
    s::uint32_t native = 0;
    s::uint32_t bits = 0;
    s::array<s::uint32_t, 4> arguments{};
  };

  // The subscripts of a reference that are arrays (ADR-065).
  struct Vectors {
    // their arrays, for the code compiled last
    s::vector<s::uint32_t> arrays{};
    s::uint32_t dims = 0;     // bit i: that of dimension i is one
  };

  // an operand and the number of its dimensions
  struct Found {
    const ASTNode* node;
    s::size_t rank;
  };

  // A node of an expression, up to operands that have one value for all
  // elements, before its operands.
  struct Part {
    const ASTNode* node;
    s::uint32_t parent;       // index of another one
    bool array;               // it has a value for each element of an array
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

  // An open implied DO of an array constructor.
  struct Trips {
    s::string name;           // of its variable
    // what mFunctionCells had for the name: the variable of a loop around it
    // or a dummy argument of the statement function
    s::optional<Cell> hidden;
    s::size_t exit;           // word to patch with the end
    s::uint32_t start;        // of the items
    s::uint32_t cells;        // TripCells
    bool temps;               // mTemps outside it
  };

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

  using KeySet = s::unordered_set<s::string, SymbolTable::KeyHash,
                                  s::equal_to<>>;

  // A unit of the file, or one of its ENTRYs.
  struct Source {
    const ASTNode* node;
    const CmpStmt* body;
    const SymbolTable* symbols;
    // nullptr: a main program or BLOCK DATA
    const s::vector<s::string_view>* parameters;
    const Function* function;                     // nullptr: no function
    s::string_view name;      // empty for a main program
    s::vector<const Entry*> entries;              // not of an ENTRY
    s::uint32_t room;         // characters any of a CHARACTER function's
                              // results may store
    int line;                 // of an intrinsic function that is passed,
                              // which has no node: where first
    bool commons;             // it has COMMON statements
    bool alternates;          // it or an ENTRY has a dummy *
    bool entry;
    bool dropped;             // another definition took its place
  };

  // A procedure of the file: a FUNCTION, a SUBROUTINE or an ENTRY of one.
  struct Procedure {
    s::size_t source;         // index into mFile
    s::size_t entry;          // 0, or 1 + its index into Source::entries
    s::uint32_t unit;         // index into Chunk::units, NO_CELLS until used
  };

  // Values DATA gives to one variable: count copies of bytes, each stride
  // bytes after the one before.
  struct Run {
    bool same_data(const Run& other) const {
      return offset == other.offset and count == other.count and
             stride == other.stride and type == other.type and
             bytes == other.bytes;
    }
    s::uint64_t end() const {
      return offset + s::uint64_t{stride} * (count - 1) + bytes.size();
    }
    bool touches(s::uint64_t begin, s::uint64_t end) const;

    s::string bytes;
    s::uint32_t offset;
    s::uint32_t count;
    s::uint32_t stride;
    s::uint32_t element;      // bytes of a value
    s::uint32_t repeated;     // equal values at the end of bytes
    s::uint32_t area;         // or NO_AREA
    s::uint32_t variable;     // index into mWritten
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

  // Characters of an element that get blanks because DATA gives the element
  // a value only in part.
  struct Partial {
    s::uint32_t variable;     // index into mWritten
    s::uint32_t begin;
    s::uint32_t end;
  };

  // Bytes of the storage for which variables that share it are compared.
  struct SharedWindow {
    static constexpr s::uint64_t SIZE = 4096;

    struct Byte {
      s::uint32_t mark = 0;
      s::uint32_t variable = 0;       // index into mWritten
      char value = 0;
    };

    s::vector<Byte> bytes = s::vector<Byte>(SIZE);    // of all variables
    s::vector<Byte> next = s::vector<Byte>(SIZE);     // of one
    s::uint64_t begin = 0;
    s::uint32_t mark = 0;     // of the last variable in the last window
  };
  static constexpr s::uint32_t NO_VARIABLE = UINT32_MAX;

  // Storage that several names share: a COMMON block, one for all units, or
  // variables that EQUIVALENCE joins, of one unit.
  struct Area {
    s::string name;           // "/B/"; "EQUIVALENCE A"
    s::uint64_t size;         // the largest of all units
    s::vector<Run> runs{};    // its initial data
    s::vector<Edge> edges{};
    s::uint64_t room = 0;     // bytes it has where it is
    s::uint32_t offset = NO_CELLS;    // until a unit that runs uses it
    s::uint32_t settled = 0;  // its bytes before that have initial values
    bool stored = false;      // the chunk has its initial data
    bool touched = false;     // Undo has it as it was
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
                              // DOs outside the one whose variable it is;
                              // CALL: index into DataList::calls
    IK kind;
  };

  // what DATA has written of a variable
  struct Written {
    s::string_view name;
    s::size_t last = SIZE_MAX;        // its last run
    s::uint64_t end = 0;      // after the last byte that is not redundant
    s::uint32_t area = NO_AREA;
  };

  struct DataItem {
    const ASTNode* node;
    Cell cell;
    s::uint64_t count;        // ARRAY: of elements
    s::uint32_t written;      // index into mWritten, or NO_VARIABLE when
                              // nothing needs the variable
    // index of its expressions in DataList::ends: first, last and step of a
    // LOOP, the subscripts of an ELEMENT, of a section first, last and step
    // of its triplets, for a vector subscript the index of its values in
    // DataList::vectors, and then its substring bounds
    s::uint32_t index;
    s::uint32_t link;         // of a LOOP its NEXT and the other way round;
                              // of a section its array in DataList::shapes
    DK kind;
  };

  struct DataLoop {
    s::int64_t value;         // of its variable
    s::int64_t step;
    s::uint64_t left;         // trips after this one
  };

  // A reference to an intrinsic in a subscript or bound, or all of one that is
  // REAL, computed again for each trip of the implied DOs with the variables
  // loops.
  struct DataCall {
    const ASTNode* node;
    s::vector<s::string_view> loops;
  };

  // One nlist/clist/ of a DATA statement while its values are assigned.
  struct DataList {
    s::vector<DataItem> items;
    s::vector<IndexOp> ops;
    s::vector<s::size_t> ends;        // of the expressions, in ops
    s::vector<DataLoop> loops;
    s::vector<DataCall> calls;
    s::vector<s::vector<ArrayDim>> shapes;    // of the arrays with sections
    s::vector<s::vector<s::int64_t>> vectors; // the vector subscripts
    const DataCall* active = nullptr;         // that is computed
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
    // it needs a dummy that is not in the list of the ENTRY
    bool skipped = false;
  };

  // What an entry step needs.
  struct StepNeeds {
    s::vector<s::size_t> steps;
    bool missing;             // a dummy that is not in the list of the ENTRY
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
    // the names in COMMON and EQUIVALENCE and the unit's own size of its
    // areas, once needed
    KeyMap<Member> members;
    umap<s::uint32_t, s::uint64_t> area_sizes;        // by index into mAreas
    KeyMap<s::optional<ParamValue>> params;   // nullopt: value not supported
    KeyMap<s::uint32_t> refs;   // of the dummies and CHARACTER results
    KeySet results;             // names of a function's other results
    // of a unit with ENTRYs: where the code at each starts, the unit's first,
    // and the refs with an argument at the one being compiled
    s::vector<s::uint32_t> starts;
    uset<s::uint32_t> given;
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
    // cells of the implied DOs in array constructors, by nesting depth
    s::vector<s::uint32_t> trip_cells;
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
    // members that a bound inquires about while they are laid out
    s::vector<s::string> unplaced;
    // the cells of the loops over elements, which never nest, and for how
    // many arrays they are enough
    s::uint32_t element_cells = NO_CELLS;
    s::uint32_t cursors = 0;
    // which loop's branch a terminal copy serves; one cell for all of them
    s::uint32_t return_cell = NO_CELLS;
    bool laying_out = false;
    bool laid_out = false;            // members and area_sizes are set
    bool equivalences = false;        // it has some
    bool runs = false;                // its code is compiled
    bool assigned_formats = false;    // it uses formats by assigned labels
    bool compares = false;    // its DATA is only compared with what is stored
  };

  // What a block of a session changed that Chunk::cut does not take back.
  struct Undo {
    struct Unit {
      UnitDesc desc;
      Source source;
      uset<s::uint32_t> callees;
      s::uint32_t index;
    };

    Chunk::Extent extent;
    s::vector<Unit> units;    // that got another definition
    s::vector<s::pair<s::uint32_t, Area>> areas;
    s::vector<s::pair<s::string, s::optional<Procedure>>> procedures;
    s::vector<s::size_t> dropped;     // indexes into mFile
    umap<s::uint32_t, s::size_t> stale;
    s::optional<s::vector<FormatLabel>> format_labels;
    // what the main program got
    s::vector<s::string> cells;
    s::vector<int> labels;
    s::vector<int> formats;
    s::vector<int> format_nodes;
    s::vector<StmtFunction*> functions;
    s::vector<const Data*> evaluated;
    // numbers and sizes from before
    s::size_t landing_labels = 0;
    s::size_t assigned_gotos = 0;
    s::size_t assigned = 0;
    s::size_t statements = 0;
    s::size_t depth = 0;
    s::size_t exit = 0;       // word of the jump at the end of it
    s::size_t areas_count = 0;
    s::size_t files = 0;
    s::size_t blocks = 0;
    s::uint64_t data_steps = 0;
    s::uint64_t records = 0;
    s::uint64_t data_bytes = 0;
    s::uint64_t shared_steps = 0;
    s::uint32_t entry_room = 0;
    s::uint32_t transfer_cell = NO_CELLS;
    int clock = 0;
    int main_clock = 0;
    bool assigned_formats = false;
    bool placed = false;      // a COMMON block got its place
  };

  // What a session keeps between its blocks (ADR-057).
  struct Session {
    // Blocks of the main program have numbers above those of all others:
    // its body never ends, but theirs are not in it.
    static constexpr int FIRST_CLOCK = 1 << 30;

    UnitState main;           // while it is not mUnit
    Undo undo;
    // of Chunk::units, those that each refers to
    s::vector<uset<s::uint32_t>> callees;
    // units compiled from a definition that is dropped, and the index of the
    // new one in mFile
    umap<s::uint32_t, s::size_t> stale;
    uset<s::uint32_t> reached;        // by the block's statements
    uset<const Data*> evaluated;      // their steps have been counted
    s::vector<int> assigned;  // the labels in ASSIGN statements before it
    // words of the jumps to the next block of the main program, and those to
    // the last one
    s::vector<s::size_t> exits;
    s::vector<s::size_t> entries;
    s::size_t statements = 0;         // of the main program, compiled so far
    s::size_t depth = 0;      // value stack slots it needs
    int clock = FIRST_CLOCK;          // the main program's mClock
    int body = 0;             // its outermost Block
    bool in_main = false;     // mUnit is the main program
    bool goes_back = false;   // the block may run code of earlier ones
  };

  [[noreturn]] void error(s::string_view message) const {
    throw compile_error(line_text(mMap, mLine) + ": " + s::string(message));
  }
  [[noreturn]] void bad_constant(s::string_view message) const {
    throw constant_error(line_text(mMap, mLine) + ": " + s::string(message));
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
  Source unit_source(const ASTNode* unit);
  void collect_units(const TransUnit& file);
  void open_unit(const Source& source);
  s::uint32_t add_unit(const Source& source);
  s::uint32_t unit_index(s::string_view name);
  s::uint32_t add_entry(const Source& source, FunType result);
  void compile_unit(s::size_t index);
  void add_dummies(s::size_t index);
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
  void compile_entries(s::size_t index);
  void compile_steps();
  void order_step(s::size_t index);
  StepNeeds step_needs(const EntryStep& step);
  void skip_step(const EntryStep& step);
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
  void constant_argument(const Var& node);
  void cell_argument(const Cell& cell);
  void element_argument(const Indexing& node);
  void substring_argument(const Substring& node);
  void value_argument();
  void call_statement(const Call& node);
  void check_alternates(const Call& node, s::uint32_t unit);
  void return_statement(const ASTNode* index);

  // storage
  void check_type(FunType type) const;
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
  s::vector<const Var*> arrays_in(const ASTNode* node) const;
  bool makes_shape(const ASTNode* node);
  bool is_constant(const ASTNode* bound);
  Int128 bound_value(const ASTNode* bound, s::string_view array);
  bool is_array(const ASTNode* node) const {
    auto* v = dynamic_cast<const Var*>(node);
    return v != nullptr and mUnit.symbols->is_array(v->name);
  }
  // the same, or a section of one
  bool names_array(const ASTNode* node) {
    return is_array(node) or is_section(node);
  }

  // array expressions (compiler_array.cpp)
  bool is_elemental(const Call& node) const;
  // the part of node without parentheses around it
  static const ASTNode* without_parens(const ASTNode* node);
  static const ASTNode* array_argument(
      const Call& node,
      s::string_view name);
  s::vector<const ASTNode*> element_operands(const ASTNode* node) const;
  s::vector<Part> parts(const ASTNode* node);
  // one of the arrays whose elements the expression node has a value for each
  // of, or NO_ARRAY
  s::uint32_t first_array(const ASTNode* node);
  s::uint32_t element_array(const ASTNode* node);
  s::size_t rank_of(const ASTNode* node) {
    s::uint32_t array = first_array(node);
    return array == NO_ARRAY ? 0 : mChunk.arrays[array].dims.size();
  }
  void conform(Elements& loop, s::uint32_t index) const;
  bool add_operands(
      Elements& loop,
      const ASTNode* node,
      s::vector<const ASTNode*>& shared);
  void open_elements(Elements loop);
  void make_array(const ExprTask& task);
  void share_operand(const ASTNode* node);
  void finish_when();
  void begin_loop();
  void finish_select();
  void finish_equal();
  void store_element();
  void end_loop();
  bool visit_element(const ASTNode* node);
  // whether node has its value from before the loop that is being compiled
  bool is_shared(const ASTNode* node) const {
    return not mElements.empty() and mElements.back().active and
           mElements.back().shared.contains(node);
  }
  void load_element(s::uint32_t cursor, FunType type, s::uint32_t ref);
  s::uint32_t element_cells(s::size_t cursors);
  void set_text_length(const Elements& loop);
  void emit_text_length(const Elements& loop);
  // a cell for a value of any type, while UnitState::args stays above it
  s::uint32_t shared_cell() {
    if (mUnit.args == mUnit.arg_cells.size())
      mUnit.arg_cells.push_back(
          allocate("argument", FunType(TY::COMPLEX, 16), 16));
    return mUnit.arg_cells[mUnit.args++];
  }
  s::uint32_t add_temporary(FunType type, s::size_t rank);
  s::uint32_t push_array(const ASTNode* node, FunType type, bool dense = true);
  void array_data(s::uint32_t index);
  void assign_array(const ASTNode* variable, const ASTNode* value);
  [[noreturn]] void no_array(const Call& node, s::size_t i);
  FunType reduction_type(IF f, const Call& node);
  void visit_reduction(IF f, const Call& node, FunType result);
  void finish_dimension();
  bool check_dimension(
      const Call& node,
      const ASTNode* dim,
      s::size_t rank);
  void finish_reduction(const ExprTask& task);

  // functions whose value is an array (compiler_product.cpp)
  s::optional<IF> array_function(const ASTNode* node) const;
  bool is_product(const ASTNode* node) const {
    return (node != nullptr and node->is_constructor()) or
           array_function(node);
  }
  s::uint32_t product_array(const ASTNode* node);
  s::vector<s::uint64_t> extents(s::initializer_list<const ASTNode*> nodes);
  s::uint32_t add_product(
      const Call& node,
      s::span<const s::uint64_t> extents);
  s::uint32_t shape_array(const Call& node, s::size_t i, bool runs = false);
  static s::string argument_text(const Call& node, s::size_t i);
  void check_rank(const Call& node, s::size_t i, s::size_t rank);
  s::optional<s::int64_t> scalar_argument(const Call& node, s::size_t i);
  s::uint64_t dimension_argument(
      const Call& node,
      s::size_t i,
      s::size_t rank);
  void same_kind(const Call& node, s::size_t i, bool lengths);
  void check_line_argument(
      const Call& node,
      s::size_t i,
      s::string_view what,
      s::span<const s::uint64_t> extents,
      s::uint64_t dim);
  s::uint32_t describe(const Call& node, IF f);
  void check_bounds(const Call& node, IF f);
  static s::vector<s::uint64_t> without_dimension(
      s::vector<s::uint64_t> extents,
      s::uint64_t dim);
  s::vector<s::uint64_t> value_extents(const Call& node, IF f);
  // the value of node as type, or the constant none without one
  void push_scalar(const ASTNode* node, FunType type, s::size_t none);
  void push_value(const ASTNode* node);
  s::uint32_t push_mask(const ASTNode* mask);
  void visit_product(const Call& node);
  const ASTNode* transposed(const ASTNode* node, FunType type);
  bool calls_library(const Call& node);
  void push_reduction(
      const Call& node,
      IF f,
      Product& product,
      s::array<s::uint32_t, 4>& arrays);
  void finish_product(const Call& node);

  // array constructors (compiler_constructor.cpp)
  static const ArrayConstructor& constructor_of(const ASTNode* node);
  s::uint32_t describe_constructor(const ArrayConstructor& node);
  s::uint64_t item_count(const ArrayConstructor& node, FunType type);
  s::uint64_t trip_count(const ImpliedDo& loop);
  void check_item(
      const ArrayConstructor& node,
      FunType type,
      const ASTNode* item);
  void push_constructor(const ArrayConstructor& node);
  void push_items(const s::vector<ASTNode*>& items);
  void begin_build(const ArrayConstructor& node);
  void finish_build();
  void append_item(const ASTNode* item);
  void append_scalar();
  void append_array(s::uint32_t source);
  void open_trips(const ImpliedDo& loop);
  void close_trips(const ImpliedDo& loop);

  // array sections (compiler_section.cpp)
  bool may_be_constant(const ASTNode* node) const;
  s::optional<s::int64_t> constant_integer(const ASTNode* node);
  // A section of an array, or a substring of each element of one. The function
  // of parser_util.h does not know those that only a vector subscript makes.
  bool is_section(const ASTNode* node) {
    return f77i::is_section(node) or has_vectors(node);
  }
  bool has_vectors(const ASTNode* node) {
    return node != nullptr and node->may_index_arrays() and
           vectors_of(indexing_of(node)).dims != 0;
  }
  Vectors& vectors_of(const Indexing& node);
  s::size_t tree_rank(const ASTNode* node);
  Found find_array(const ASTNode* node);
  s::size_t function_rank(const Call& node, IF f);
  s::optional<s::uint64_t> tree_count(const ASTNode* node);
  s::optional<s::uint64_t> count_trips(
      const ASTNode* first,
      const ASTNode* last,
      const ASTNode* step);
  s::optional<s::int64_t> plain_integer(const ASTNode* node);
  void number_arrays(const Indexing& node);
  s::uint32_t describe_section(const ASTNode* node);
  void check_subscript(const ASTNode* node);
  void check_vector(const ASTNode* index);
  void check_vector_target(const ASTNode* node);
  s::optional<s::vector<s::int64_t>> constant_vector(const ASTNode* index);
  void push_section(const ASTNode* node);
  void push_section_place(const ASTNode* node);
  void finish_section(const ASTNode* node);
  void finish_section_place(const ASTNode* node);
  // Tasks that describe the array of the section node, and then copy its
  // elements if they do not follow each other, or in any case; the array.
  s::uint32_t push_gathered(const ASTNode* node, bool copies = false) {
    s::uint32_t array = product_array(node);
    if (has_vectors(node)) push_vector_gather(node);
    else if (copies or not simply_contiguous(node))
      push_task(EK::GATHER, nullptr, FunType(copies ? TY::LOGICAL : TY::VOID),
                array);
    push_task(EK::PRODUCE, node);
    return array;
  }
  // The task that copies the elements of a section with vector subscripts:
  // the last one before anything uses them.
  void push_vector_gather(const ASTNode* node) {
    if (has_vectors(node))
      push_task(EK::GATHER, nullptr, FunType(TY::VOID), product_array(node));
  }
  // The array of the section node after the code that describes it, and with
  // reads set, if it has vector subscripts, copies its elements.
  s::uint32_t compile_section(const ASTNode* node, bool reads) {
    s::size_t base = mTasks.size();
    if (reads) push_vector_gather(node);
    push_task(EK::PRODUCE, node);
    run_tasks(base);
    return product_array(node);
  }
  // The task that copies what push_gathered copied back, if node is a
  // section: it goes before that of the use.
  void push_scatter(const ASTNode* node) {
    if (is_section(node) and not indexing_of(node).constant and
        not simply_contiguous(node))
      push_task(EK::SCATTER, nullptr, FunType(TY::VOID), product_array(node));
  }
  bool simply_contiguous(const ASTNode* node);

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
  // A reference to f, whose natives take Refs or Targets of variables. Its
  // tasks go before those of the arguments, count of which are values.
  void push_ref_function(IF f, FunType result, s::size_t count);
  void finish_ref_function(IF f, s::size_t count, FunType result);
  // f uses the state of the program (ADR-058); dummies are those of the
  // subroutine of the same name.
  void visit_system(
      IF f,
      const Call& node,
      s::span<const DummyInfo> dummies,
      FunType result);
  void push_target(const ASTNode* node, const DummyInfo& dummy);
  void finish_target(const ASTNode* node, s::size_t form);
  void visit_inquiry(s::string_view name, const ASTNode* node, FunType result);
  void check_time_argument(const Call& node) const;
  void visit_len(const ASTNode* node, FunType result);
  void push_array_text(const ASTNode* node, bool dense = true);
  void visit_sizeof(const Call& node, FunType result);
  void visit_bound(IF f, const Call& node, s::size_t count, FunType result);
  void finish_bound(const Call& node, s::uint32_t what);
  static Int128 bound_of(const ArrayDesc& array, s::uint32_t what, Int128 k);
  void visit_out_of_range(
      const Call& node,
      s::size_t count,
      FunType result);
  void check_range(FunType type) const;
  void visit_transfer(const Call& node, FunType result);
  // The top operand is the value whose bytes are those of the result.
  void finish_transfer(FunType type);
  void finish_text_transfer(FunType type);
  void text_of_transfer();
  void store_transfer(FunType type);
  bool intrinsic_call(const Call& node);
  void check_subroutine_arguments(
      const Call& node,
      const SubroutineInfo& info);
  void check_dummy_argument(
      const Call& node,
      s::size_t i,
      const DummyInfo& dummy);
  void system_call(IF f, const Call& node, const SubroutineInfo& info);
  void subroutine_argument(const Call& node, s::size_t i, FunType type);
  void store_result(const Call& node, s::size_t i, FunType type);
  s::uint32_t intrinsic_unit(s::string_view name, const IntrinsicInfo& info);
  static s::vector<FunType> passed_types(
      s::string_view name,
      const IntrinsicInfo& info);
  void compile_intrinsic_unit(s::size_t index);

  // COMMON and DATA (compiler_data.cpp)
  // runs work with an empty chunk in place of the program's
  template <typename Work>
  void aside(Work work);
  void measure_areas(s::size_t first);
  void lay_out_areas();
  s::int64_t item_offset(const ASTNode* item);
  s::optional<StorageLayout::Error> lay_out(StorageLayout& layout);
  void add_areas(
      const StorageLayout& layout,
      const s::vector<s::uint32_t>& blocks,
      const s::vector<int>& lines);
  s::optional<Member> area_member(s::string_view name);
  s::uint32_t area_offset(s::uint32_t index);
  void initialize_unit(s::size_t first = 0);
  void initialize_lists(const s::vector<const Data*>& lists);
  void initialize_others();
  template <typename Wanted>
  bool uses_common(const CmpStmt& body, Wanted wanted) const;
  template <typename Wanted>
  bool initializes(const Data& list, Wanted wanted);
  static s::vector<const Data*> data_lists(
      const CmpStmt& body,
      s::size_t first = 0);
  void initialize(const Data& node);
  void open_list(const Data& node);
  void add_item(const ASTNode* node);
  void add_index(const ASTNode* node, s::int64_t missing);
  bool uses_loop(const ASTNode* root) const;
  void add_call(const ASTNode* node);
  s::int64_t call_value(const DataCall& call);
  s::int64_t data_integer(const ASTNode* node);
  s::vector<s::int64_t> data_vector(const ASTNode* index);
  ConstantEnv data_env();
  // of the variable name of an implied DO of mData.active
  s::optional<Constant> loop_value(s::string_view name) const;
  IndexOp index_leaf(const ASTNode* node);
  s::int64_t index_value(s::size_t index);
  bool enter_loop(const DataItem& item, s::size_t at);
  void assign_element(const DataItem& item);
  s::uint64_t subscript_offset(
      const DataItem& item,
      const ArrayDim& dim,
      s::int64_t subscript) const;
  void assign_section(const DataItem& item);
  void assign_part(const DataItem& item, s::uint64_t offset, s::size_t index);
  void count_steps(Int128 steps, s::string_view what);
  void assign(
      const DataItem& item,
      s::uint64_t offset,
      FunType type,
      s::uint64_t count);
  bool next_value();
  void convert_value(FunType type);
  Operand data_value(const ASTNode* node);
  Constant in_range(
      const Operand& operand,
      FunType type,
      s::string_view what) const;
  void blank_element(
      const DataItem& item,
      s::uint64_t offset,
      s::uint64_t size);
  void add_values(
      s::uint32_t variable,
      s::uint64_t offset,
      s::uint64_t count);
  void count_record(s::uint64_t size, s::uint64_t records = 1);
  void keep_runs();
  void check_shared(s::span<const Run> runs);
  void count_shared(s::uint64_t steps);
  void check_window(
      SharedWindow& window,
      const s::vector<const Run*>& order,
      const s::vector<s::uint32_t>& hits);
  void store_run(const Run& run);
  s::vector<s::pair<s::uint32_t, s::uint32_t>> store_blanks(Area& area);
  void store_area(Area& area);

  // sessions (compiler_session.cpp)
  bool in_main() const { return mSession != nullptr and mSession->in_main; }
  // the area is about to change
  void touch(s::uint32_t index);
  // the unit being compiled refers to unit
  void note_callee(s::uint32_t unit);
  void begin_block();
  void finish_block();
  void undo_block();
  void undo_main();
  void enter_main();
  void leave_main();
  void set_procedure(const s::string& key, s::optional<Procedure> procedure);
  void drop_source(s::size_t index);
  void add_definition(Source source);
  void check_interface(s::uint32_t unit, const Source& source) const;
  void check_late_data(s::size_t first);
  void grow_areas();
  void move_storage(const StorageMove& move);
  void raise_rooms();
  s::uint32_t compile_statements(const Prog& main);
  void open_main(const Prog& main);
  s::uint32_t compile_main(const Prog& main);
  void resolve_block(s::uint32_t start);
  void compile_reached();
  void replace_unit(s::uint32_t index, s::size_t from);
  // whether the name, a key, or its area has storage from an earlier block
  bool is_placed_before(s::string_view name);

  // constant expressions with arrays (compiler_constant.cpp)
  // the value of a variable is needed
  void need_value() const {
    if (mEvaluation != nullptr) throw not_constant{};
  }
  // the bounds of an array that is no temporary one
  void need_bounds(const ArrayDesc& array) const {
    if (array.adjustable != 0 or array.open) need_value();
  }
  // A constant goes into code that computes one: it must not wrap around.
  void need_range(const Constant& value, FunType type) const {
    if (mEvaluation != nullptr and type.type == TY::INTEGER and
        not fits_integer(value.integer, type.size))
      bad_constant(range_error(type.size));
  }
  // the elements of an array are needed, or those of a section of it
  void need_elements(const ASTNode* node) {
    if (mEvaluation == nullptr or not names_array(node)) return;
    auto* var = is_section(node) ? indexing_of(node).variable
                                 : static_cast<const Var*>(node);
    if (not is_constant_array(var->name)) need_value();
  }
  // a variable, an element of an array or a part of one, not of a PARAMETER
  bool may_define(const ASTNode* node) const {
    if (not is_variable_node(node)) return false;
    if (auto* sub = dynamic_cast<const Substring*>(node)) node = sub->target;
    if (auto* element = dynamic_cast<const Indexing*>(node))
      return not element->constant;
    auto sym = mUnit.symbols->find(static_cast<const Var*>(node)->name);
    return not sym or not sym->get().is_param();
  }
  bool is_constant_array(s::string_view name) const {
    auto sym = mUnit.symbols->find(name);
    return sym and sym->get().is_constant_array() and
           not is_function_dummy(name);
  }
  template <typename Value, typename Compute>
  static s::optional<Value> evaluate(
      const ASTNode& node,
      const ConstantEnv& env,
      Compute compute);
  Cell constant_cell(s::string_view name, const Param& param);
  bool constant_element(const Indexing& element);
  Cell inquired_cell(s::string_view name, FunType type);
  Constant run_constant(FunType type);
  ConstantValue value_of(const ASTNode* node);
  static ConstantValue value_of(const Param& param, Evaluation& evaluation);
  void define_known(s::string_view name);
  ConstantArray scalar_of(const ASTNode* node, FunType type);
  ConstantArray elements_of(const ASTNode* node, FunType type);
  s::vector<s::int64_t> integers_of(const ASTNode* node);
  static s::vector<s::int64_t> integers_in(const ConstantArray& array);
  s::optional<s::vector<s::int64_t>> known_integers(const ASTNode* node);
  Constant known_constant(const ConstantValue& value) {
    Constant constant{.integer = value.integer, .re = value.re,
                      .im = value.im};
    if (value.type.type != TY::CHARACTER) return constant;
    constant.text = add_text(value.text);
    constant.length = static_cast<s::uint32_t>(value.text.size());
    return constant;
  }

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
  // the operand that all waiting tasks leave
  Operand finish_operand() {
    run_tasks(0);
    return pop_operand();
  }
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
  [[noreturn]] void no_scalar(const ASTNode* section);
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
      finish_comparison(node.op, type_of(&node));
    else
      finish_arithmetic(node, node.op == BOP::POW and
                                  type_of(node.right).type == TY::INTEGER and
                                  type_of(&node).type != TY::INTEGER);
  }
  void finish_arithmetic(const BinaryOp& node, bool int_power);
  void finish_comparison(BOP op, FunType result);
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
      check_subscript(indexes[i]);
      push_visit_as(indexes[i], FunType(TY::INTEGER, 8));
    }
  }
  s::uint32_t subscripted_array(const Indexing& node, const Cell& array) const;
  s::uint32_t subscripted_array(const Indexing& node) {
    return subscripted_array(
        node, cell(node.variable->name, node.variable->rtype));
  }
  Place element_place(const Indexing& node);
  void push_loaded(const Place& place, s::size_t code, s::size_t depth);
  Constant complex_constant(s::string_view text, s::size_t part);
  double complex_part(s::string_view text, s::size_t size);
  s::string constant_text(const Constant& value) const {
    return mChunk.text.substr(value.text, value.length);
  }
  static bool same_value(const Constant& value, const Param& node);
  bool is_exact(const ASTNode* node);
  void define_param(const Param& node);

  // statements
  static bool is_executable(const ASTNode* node);
  bool is_procedure_name(const ASTNode* node) const;
  void use_polls();
  void emit_poll() {
    if (mPolls) emit(Op::POLL, {static_cast<s::uint32_t>(Op::HALT)});
  }
  void compile_body(const s::vector<ASTNode*>& body, s::size_t first = 0);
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
  void inquire(const IoStmt& node);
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
  void add_label(int label, s::uint32_t target, int block) {
    const Block& b = mBlocks[block];
    mChunk.labels.push_back(LabelTarget{label, target,
                                        static_cast<s::uint32_t>(b.enter),
                                        static_cast<s::uint32_t>(b.exit)});
  }
  void resolve_labels();
  int open_block() {
    mBlocks.push_back(Block{mClock++, INT32_MAX});
    return static_cast<int>(mBlocks.size()) - 1;
  }
  void close_block(int block) { mBlocks[block].exit = mClock++; }

private:
  const SourceMap* mMap;  // nullptr: no included lines
  Evaluation* mEvaluation = nullptr;        // see constant_value
  s::unique_ptr<Session> mSession;  // nullptr: a file
  s::uint64_t mStorageLimit = MAX_STORAGE;
  s::uint64_t mCheckTrips = 0;      // left to check_vector_target
  Chunk mChunk;
  UnitState mUnit;
  s::vector<Source> mFile;          // all units of the file
  KeyMap<Procedure> mProcedures;
  s::uint32_t mEntryRoom = 0;       // the largest Source::room of the file
  KeyMap<s::uint32_t> mAreaNames;           // index into mAreas
  s::vector<Area> mAreas;
  DataList mData;
  s::vector<Run> mRuns;             // of the unit
  s::vector<Written> mWritten;
  umap<s::string_view, s::uint32_t> mWrittenNames;  // index into mWritten
  s::vector<Partial> mPartials;
  // of the program's DATA so far
  s::uint64_t mDataSteps = 0;       // of implied DOs
  s::uint64_t mRecords = 0;
  s::uint64_t mDataBytes = 0;       // of their patterns
  s::uint64_t mSharedSteps = 0;     // to compare values of shared storage
  s::vector<Source> mSources;       // of Chunk::units
  KeyMap<s::uint32_t> mIntrinsicUnits;      // index into Chunk::units
  umap<const ASTNode*, FunType> mTypes;     // of those the parser left UNKNOWN
  umap<const ASTNode*, Product> mProducts;
  umap<const Indexing*, Vectors> mVectors;  // of those that may have some
  // function_rank of references that may be arrays
  umap<const ASTNode*, s::size_t> mRanks;
  // the elements that each trip of an implied DO in an array constructor adds;
  // 0 if that is not constant
  umap<const ASTNode*, s::uint32_t> mTripItems;
  // the dummies of the statement function being compiled
  KeyMap<Cell> mFunctionCells;
  const StmtFunction* mFunction = nullptr;
  s::string mUnitPrefix;    // of names in the listing: "S." in unit S
  KeyMap<s::uint32_t> mNames;               // index into Chunk::names
  umap<Slot, s::uint32_t> mConstants;       // index into Chunk::constants
  s::vector<ExprTask> mTasks;
  s::vector<Operand> mOperands;
  s::vector<Elements> mElements;    // open ones
  s::vector<Build> mBuilds;         // open ones
  s::vector<Trips> mTrips;          // open ones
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
  bool mPolls = false;              // a procedure handles signals
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_COMPILER_H
