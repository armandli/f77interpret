#ifndef F77INTERPRET_INTERP_VM_H
#define F77INTERPRET_INTERP_VM_H

#include <cfenv>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include <algorithm>
#include <array>
#include <istream>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <alias.h>
#include <array_layout.h>
#include <chunk.h>
#include <exact.h>
#include <exception.h>
#include <format_code.h>
#include <format_input.h>
#include <format_output.h>
#include <intrinsics.h>
#include <io_error.h>
#include <list_input.h>
#include <list_output.h>
#include <raw_editor.h>
#include <record_reader.h>
#include <record_writer.h>
#include <source_map.h>
#include <system_state.h>
#include <unit_table.h>

namespace f77i {

struct Factor;

struct VMOptions {
  // of the program; that of number 0 is its name
  s::vector<s::string> arguments;
  // every instruction goes to the error stream before it runs, after the
  // value stack
  bool trace = false;
  // write each output record at once (a terminal)
  bool flush_records = false;
  // the chunk grows from block to block (ADR-057): run_block() instead of
  // run()
  bool session = false;
  // most elements of a temporary array
  s::uint64_t max_elements = UINT64_MAX;
  // the trips of loops that evaluate may still run (VM::spend); it counts them
  // down. nullptr: any number
  s::uint64_t* trips = nullptr;
};

// Runs a chunk (ADR-047, ADR-048): a loop over its instructions with one
// value stack and the units' static storage. Storage starts as zero bytes,
// CHARACTER variables as blanks. A unit is never active twice, so what a call
// needs (its Refs, the return address) has a fixed place as well.
struct VM : private NativeEnv {
  // in is read by unit 5 and PAUSE; map names the lines of included files
  VM(
      const Chunk& chunk,
      s::istream& in,
      s::ostream& out,
      s::ostream& err,
      const SourceMap* map = nullptr,
      VMOptions options = {});

  // Runs the program and returns its exit status; a run-time error throws
  // execution_error("line N: ..."). The output is written in both cases.
  int run();
  // Runs the code of an expression and returns the slots of its value, which
  // are there as long as the VM. INTEGER arithmetic that does not fit its kind
  // is an error instead of wrapping around.
  const Slot* evaluate();
  // the dimensions that the array index of the chunk has now
  s::span<const ArrayDim> dims(s::uint32_t index) const {
    return {mArrays[index].dims, mArrays[index].rank};
  }

  // An interactive session: one VM, made while the chunk is empty.
  // The bytes of static storage the program may use. All of them have an
  // address from the start, and memory once they are used, so that nothing
  // moves when there is more of it.
  s::uint64_t reserve_storage();
  // Runs the code from offset start on, after a block was compiled: up to a
  // SUSPEND, or to the end of the session, whose exit status is returned. A
  // run-time error throws execution_error("line N: ..."); what the block has
  // done until then stays, and the next one can run.
  s::optional<int> run_block(s::uint32_t start);
  // The session ends: closes all units, and throws execution_error if one of
  // them could not be written.
  void finish();
  // The next line of input, without its newline, which no READ gets any more;
  // what one has left of the last line is dropped. False at the end.
  bool next_line(s::string& line) { return mFiles.next_line(line); }
  // the lines of input that the program and next_line() have passed
  int input_lines() { return mFiles.input_lines(); }

protected:
  // what an instruction copies or adds up in the time of a trip
  static constexpr s::uint64_t TRIP_BYTES = 256;
  // an element of size bytes for this: a small one takes as long as others
  static s::uint64_t element_work(s::uint64_t size) {
    return s::max<s::uint64_t>(size, 8);
  }
  // what execute() returns for a SUSPEND
  static constexpr int SUSPENDED = -1;

  // Memory for the texts that expressions make, given back at the end of the
  // statement: up to the mark of the unit's call, since the texts of the
  // statements that wait for it are below. An array that grows (ADR-063) can
  // have a block of its own, which is freed when the array has moved.
  struct TempText {
    // Of a block: from new, or size bytes from mmap.
    struct FreeBlock {
      void operator()(char* p) const;

      s::size_t size = 0;
    };
    struct Mark {
      s::size_t block = 0;
      s::size_t used = 0;
    };
    struct Block {
      s::unique_ptr<char[], FreeBlock> data;
      s::size_t size;         // 0 after free_own
      bool own = false;       // has nothing but one growing array
    };
    static constexpr s::size_t FIRST = 4096;
    // blocks of their own with more come from mmap, since malloc may keep what
    // is freed (macOS); not smaller ones, whose pages would be new each time a
    // statement runs
    static constexpr s::size_t LARGE = 1 << 26;

    TempText() : blocks() { add_block(FIRST); }
    char* allocate(s::size_t bytes) {
      if (top.used + bytes > blocks[top.block].size) next_block(bytes);
      char* p = blocks[top.block].data.get() + top.used;
      top.used += bytes;
      return p;
    }
    // the same, in a block of its own if this one has no room
    char* allocate_own(s::size_t bytes);
    // frees the block that has nothing but the array at p, if there is one
    void free_own(const char* p);
    // keeps one block more than needed, for the next statement
    void release(Mark mark) {
      top = mark;
      if (mark.block < trimmed) trim();
    }
    // frees the blocks after the one that follows top, and that one, too, if
    // it comes from mmap
    void trim();
    void add_block(s::size_t size) {
      blocks.push_back(Block{{new char[size], FreeBlock{}}, size});
      trimmed = SIZE_MAX;
    }
    void next_block(s::size_t bytes);

    s::vector<Block> blocks;
    Mark top;               // of the free memory
    // trim() has nothing to free with top in this block or a later one
    s::size_t trimmed = SIZE_MAX;
  };
  struct Free {
    void operator()(void* p) const { s::free(p); }
  };
  // Of the static storage: calloc'ed, or size bytes from mmap.
  struct FreeStorage {
    void operator()(void* p) const;

    s::size_t size = 0;
  };

  // How much of the chunk the tables below have.
  struct Loaded {
    s::size_t moves = 0;
    s::size_t variables = 0;
    s::size_t initials = 0;
    const s::uint32_t* code = nullptr;
    s::uint32_t revision = 0;
  };

  // the state of a unit
  struct Unit {
    const s::uint32_t* entry;
    const s::uint32_t* return_ip;     // while active
    Unit* caller;
    Ref* refs;
    Slot result;            // address of the result's cell
    TempText::Mark temps;   // where its own begin
    Unit* owner;            // of an ENTRY its unit, else itself
    Slot index;             // of its alternate return, 0 for a plain one
    s::uint32_t params;     // number of refs a call sets
    bool active;            // of the owner: it or one of its ENTRYs is
  };

  // An array as it is now: a dummy's differs from call to call.
  struct Array {
    Slot address;
    s::uint64_t extent;     // bytes
    s::uint64_t count;      // elements, as declared
    ArrayDim* dims;
    s::uint32_t size;       // of an element
    s::uint32_t rank;
    bool text;
    bool strided;           // a section with gaps between its elements
    // of a section with vector subscripts, until GATHER has copied it: the
    // offset in the code of the operands of its SECTION_LIST, else 0
    s::uint32_t list = 0;
  };

  // The storage of an automatic object: as large as it was at most, kept
  // from call to call.
  struct Buffer {
    s::unique_ptr<unsigned char, Free> data;
    s::uint64_t size = 0;
  };

  // The IOSTAT= variable of a statement and the errors it handles.
  struct ErrorControl {
    unsigned char* iostat = nullptr;
    s::uint32_t iostat_size = 0;
    s::uint32_t handled = 0;  // HANDLE_*
  };

  // What the opcodes before an I/O statement say about it.
  struct IoControl {
    static constexpr s::int64_t STANDARD = INT64_MIN;

    const FormatCode* format = nullptr;       // list-directed
    s::int64_t unit = STANDARD;               // 5 or 6
    char* file = nullptr;     // an internal file
    s::size_t record = 0;     // bytes of a record of it
    s::uint64_t records = 0;
    ElementPlaces places;     // of the records, if there are gaps between them
    s::int64_t rec = 0;       // REC=
    ErrorControl errors;
    bool array = false;       // the internal file is one
    bool has_rec = false;
    bool formatted = true;    // list-directed ones too
  };

  // A READ, WRITE or PRINT that is running. A function in its list may run
  // others.
  struct IoStatement {
    ListOutput list;
    FormatOutput format;
    RawOutput raw_output;
    ListInput list_input;
    FormatInput input;
    RawInput raw_input;
    InternalWriter internal;
    InternalReader source;
    OutputEditor* output;     // list, format or raw_output
    InputEditor* reads;       // input, list_input or raw_input
    IoEditor* editor;         // that of output or reads which is in use
    IoUnit* unit;             // nullptr: an internal file, or an error
    ErrorControl errors;
  };

  // Thrown by a handler of a signal that ends the program, through the
  // statement that waited for input or time.
  struct ProgramEnd {
    int status;
  };

  // Runs the active unit with a value stack from top on, up to a HALT: the
  // exit status.
  int execute(Slot* top) {
    return mTrace ? execute<true>(top) : execute<false>(top);
  }
  template <bool TRACE>
  int execute(Slot* top);
  // The main program, or a block of a session.
  int execute_main();
  // Runs the handlers of the signals that have come (SignalQueue::run).
  bool run_handlers();
  void set_up();
  // gives what the chunk has got its place in the tables, and new storage its
  // initial values
  void extend();
  void load_units(s::size_t first);
  void load_arrays(s::size_t first);
  // after a run-time error: no unit but the main program is active, and no
  // I/O statement runs
  void recover();
  void cancel_statement(IoStatement& statement);
  void initialize(const InitialData& initial);
  // before each instruction, or, in evaluate, check_exact
  void trace(const s::uint32_t* ip, const Slot* top) const;
  void check_exact(const s::uint32_t* ip, const Slot* top) const;
  void check_exact(
      const s::uint32_t* ip,
      const Native& native,
      const Slot* args) const
  {
    s::string fault = constant_fault(native, args);
    if (not fault.empty()) fail(ip, fault);
  }
  // Takes the cost of the instruction at ip from *mTripsLeft: the trip of a
  // loop that it ends, what it reads of arrays and texts. Not inlined: other
  // constants, which have no limit, would take 5% longer.
  [[gnu::noinline]] void spend(const s::uint32_t* ip, const Slot* top) const;
  void spend(const s::uint32_t* ip, s::uint64_t trips) const {
    if (trips > *mTripsLeft) {
      *mTripsLeft = 0;
      fail(ip, "the constant expression takes too long");
    }
    *mTripsLeft -= trips;
  }
  // An INTEGER of size bytes gets the value.
  void check_stored(
      const s::uint32_t* ip,
      s::int64_t value,
      s::size_t size) const
  {
    if (mExact and not fits_integer(value, size)) fail(ip, range_error(size));
  }
  // ip is within the failing instruction, or just past it; the message ends
  // with the calls that lead there
  [[noreturn]] void fail(const s::uint32_t* ip, s::string message) const;
  s::string line_at(const s::uint32_t* ip) const {
    auto offset = static_cast<s::size_t>(ip - mChunk.code.data());
    return line_text(mMap, mChunk.line_at(offset == 0 ? 0 : offset - 1));
  }

  // calls and what is done on entry (vm_call.cpp)
  bool is_procedure(const Ref& ref) const {
    auto units = reinterpret_cast<s::uintptr_t>(mUnits.data());
    return ref.address >= units and
           ref.address < units + mUnits.size() * sizeof(Unit);
  }
  bool is_missing(const Ref& ref) const {
    return ref.address == reinterpret_cast<s::uintptr_t>(&mMissing);
  }
  // of what LOSE_REF is for
  bool is_lost(const Ref& ref) const {
    return ref.address == reinterpret_cast<s::uintptr_t>(&mLost);
  }
  static Ref no_ref(const unsigned char& reason) {
    return Ref{reinterpret_cast<s::uintptr_t>(&reason), 0, NO_LENGTH};
  }
  // CLEAR
  void clear(const UnitDesc& unit);
  const s::uint32_t* call(
      Unit& unit,
      const Slot* args,
      s::size_t count,
      const s::uint32_t* ip);
  s::int64_t handler_unit(const s::uint32_t* ip, const Slot* at);
  Unit& dummy_procedure(const s::uint32_t* ip);
  void set_length(const s::uint32_t* ip, s::uint32_t ref, s::int64_t length);
  // Slot is the address of the automatic object's storage
  Slot automatic(
      const s::uint32_t* ip,
      s::uint32_t ref,
      s::uint64_t bytes,
      bool text);
  void bind(const s::uint32_t* ip, s::uint32_t index, const Slot* bounds);
  Ref element_ref(const Array& array, Slot address) const {
    auto extent = static_cast<s::uint32_t>(array.address + array.extent -
                                           address);
    return Ref{address, extent, array.text ? array.size : extent};
  }
  Ref substring_ref(
      const s::uint32_t* ip,
      Ref ref,
      s::int64_t first,
      s::int64_t last) const;
  char* temp_text(const s::uint32_t* ip, s::size_t size);
  char* native_text(s::size_t size) override {
    return temp_text(mNativeIp, size);
  }
  [[noreturn]] void native_error(s::string_view message) override {
    fail(mNativeIp, s::string(message));
  }
  s::string native_calls() override;
  // what BOUND gives for the array index and dimension dim, from 1, or 0
  s::int64_t array_bound(
      const s::uint32_t* ip,
      s::uint32_t index,
      s::uint32_t what,
      s::int64_t dim) const;
  Ref copy_ref(const s::uint32_t* ip, s::string_view text);
  // reports the ref of the dummy argument name if it stands for no data
  void check_data(
      const s::uint32_t* ip,
      const s::string& name,
      const Ref& ref) const;
  // the bytes of a ref do not hold needed ones
  [[noreturn]] void bad_ref(
      const s::uint32_t* ip,
      s::uint32_t ref,
      s::uint64_t needed) const;
  // the procedure of the CALL_REF with its operands at ip cannot be called
  [[noreturn]] void bad_procedure(const s::uint32_t* ip) const;
  // the dummy CHARACTER function a ref stands for has no length
  [[noreturn]] void bad_length(const s::uint32_t* ip, s::uint32_t ref) const;
  // index of dimension dim is not valid
  [[noreturn]] void bad_index(
      const s::uint32_t* ip,
      s::uint32_t array,
      s::size_t dim,
      s::int64_t index) const;
  // the element the subscripts give is not within the actual argument
  [[noreturn]] void bad_element(
      const s::uint32_t* ip,
      s::uint32_t array) const;

  // array expressions (vm_array.cpp); ip is at the operands of FILL, COPY,
  // ELEMENTS and END_ELEMENTS
  void fill_array(const s::uint32_t* ip);
  void fill_section(const s::uint32_t* ip, const unsigned char* value);
  void copy_array(const s::uint32_t* ip);
  void copy_section(const s::uint32_t* ip);
  // false if the arrays have no elements
  bool open_elements(const s::uint32_t* ip);
  void open_rows(const s::uint32_t* ip, Slot destination);
  // The cursors go to the next row of sections; ip is at the operands of
  // NEXT_ELEMENTS. False if there is none.
  bool next_row(const s::uint32_t* ip);
  void close_elements(const s::uint32_t* ip);
  void check_shapes(const s::uint32_t* ip, s::uint32_t a, s::uint32_t b) const;
  // gives the temporary array its shape, its elements, their size and memory
  void make_temporary(
      const s::uint32_t* ip,
      s::uint32_t index,
      s::span<const s::uint64_t> extents,
      s::uint64_t count,
      s::uint64_t size);
  // own: see TempText::allocate_own
  char* temp_array(
      const s::uint32_t* ip,
      s::uint64_t bytes,
      bool own = false);
  // the place of the elements of an array that need not follow each other
  Layout layout(const s::uint32_t* ip, s::uint32_t index) const;
  // whether values computed of the array from may be stored in to at once
  bool may_store(s::uint32_t to, s::uint32_t from) const;
  // the elements of an array one after the other from address on
  Layout dense_layout(const Array& array, Slot address);
  void scatter(const s::uint32_t* ip, s::uint32_t index, Slot from);

  // whether the steps between the elements are those of a dense array
  static bool is_contiguous(const Array& array);

  // array sections (vm_section.cpp); ip is at the operands of SECTION and
  // SECTION_AT, at at the values these take
  void open_section(const s::uint32_t* ip, const Slot* at);
  void place_section(const s::uint32_t* ip, const Slot* at);
  // The section has its shape and address: sets the rest.
  void settle_section(const s::uint32_t* ip);
  // Of each element only the characters that the SUBSTR_* bits given say; ip
  // is just past the index of the array's name.
  void cut_section(
      const s::uint32_t* ip,
      s::uint32_t index,
      s::uint32_t parent,
      s::uint32_t given,
      const Slot* at);
  void gather(const s::uint32_t* ip);
  // sections with vector subscripts; ip of the first is at the operands of
  // SECTION_LIST, else at those of the instruction that uses the elements
  void open_list_section(const s::uint32_t* ip, const Slot* at);
  // Reads the vector subscripts now. The section has elements.
  ListedLayout listed_layout(const s::uint32_t* ip, s::uint32_t index);
  // Of a section without elements: as gfortran does, from the last dimension
  // on to one that is empty.
  void check_vectors(const s::uint32_t* ip);
  // Calls work(steps) for the values of the array vector, subscripts of the
  // dimension dim of the array from, with their distance from the lower bound,
  // which must be less than extent.
  template <typename Work>
  void each_subscript(
      const s::uint32_t* ip,
      s::uint32_t vector,
      s::uint32_t from,
      s::uint32_t dim,
      Slot extent,
      Work work) const;
  void gather_listed(const s::uint32_t* ip);
  void copy_listed(const s::uint32_t* ip);

  // array constructors (vm_constructor.cpp); ip is at the operands of BUILD,
  // APPEND_S, APPEND_ARRAY, BUILT, MARK or FREE_TRIP
  void begin_build(const s::uint32_t* ip);
  [[noreturn]] void too_large(
      const s::uint32_t* ip,
      s::uint64_t count) const;
  void grow_build(
      const s::uint32_t* ip,
      s::uint32_t index,
      s::uint64_t count);
  void set_build_length(
      const s::uint32_t* ip,
      s::uint32_t index,
      s::uint64_t length,
      bool fits);
  void append_text(const s::uint32_t* ip, s::string_view text);
  void append_array(const s::uint32_t* ip);
  void finish_build(const s::uint32_t* ip);
  void reserve_trips(const s::uint32_t* ip, const Slot* limits);
  void mark_trip(const s::uint32_t* ip);
  void free_trip(const s::uint32_t* ip);

  // functions whose value is an array (vm_product.cpp): the operands of
  // PRODUCE at ip, its slots at at
  struct View;
  void produce(const s::uint32_t* ip, const Slot* at);
  View view(const s::uint32_t* ip, s::uint32_t index) const;
  static View ref_view(const Slot* at);
  // the array for the value, whose dimensions have extents
  unsigned char* open_product(
      const s::uint32_t* ip,
      s::span<const s::uint64_t> extents,
      s::uint64_t size);
  // the dimension DIM, from 0
  s::uint32_t line_dimension(
      const s::uint32_t* ip,
      s::int64_t dim,
      s::uint32_t rank) const;
  void check_lines(
      const s::uint32_t* ip,
      const View& array,
      const View& other,
      s::uint32_t dim,
      s::string_view what) const;
  void multiply(const s::uint32_t* ip);
  void check_products(
      const s::uint32_t* ip,
      const Factor& a,
      const Factor& b,
      s::size_t m,
      s::size_t k,
      s::size_t n,
      s::size_t size) const;
  void reshape(const s::uint32_t* ip);
  void transpose(const s::uint32_t* ip);
  void spread(const s::uint32_t* ip, const Slot* at);
  void pack(const s::uint32_t* ip, const Slot* at);
  void unpack(const s::uint32_t* ip, const Slot* at);
  void shift(const s::uint32_t* ip, const Slot* at);
  void put_bounds(const s::uint32_t* ip);
  void transfer(const s::uint32_t* ip, const Slot* at);
  void locate(const s::uint32_t* ip, const Slot* at);
  void reduce(const s::uint32_t* ip, const Slot* at);

  // the code offset of label for the assigned GO TO at ip
  s::uint32_t label_target(const s::uint32_t* ip, s::int64_t label) const;

  // I/O statements (vm_io.cpp)
  const FormatCode& run_time_format(s::string_view text, s::uint32_t site);
  const FormatCode& label_format(
      const s::uint32_t* ip,
      s::uint32_t unit,
      s::int64_t label) const;
  // makes a statement the current one; its control
  IoControl begin_statement(s::uint32_t handled);
  // the statement ends, and the one that waits for it goes on
  void end_statement();
  void begin_output(const s::uint32_t* ip, s::uint32_t handled);
  void end_output(const s::uint32_t* ip);
  void begin_input(const s::uint32_t* ip, s::uint32_t handled);
  void end_input(const s::uint32_t* ip);
  // an error goes into IOSTAT=, or ends the program if nothing handles it
  void io_failed(
      const s::uint32_t* ip,
      const ErrorControl& errors,
      IoError error,
      const s::string& message) const;
  // for ERR=, END= and IERRNO
  void set_last_error(IoError error) {
    mLastError = error;
    if (is_system_error(error)) mSystem.note_error(static_cast<int>(error));
  }
  void check_statement(const s::uint32_t* ip) const {
    const IoEditor& editor = *mStatement->editor;
    if (editor.failed())
      io_failed(ip, mStatement->errors, editor.error(), editor.message());
  }
  // the unit of the READ or WRITE; status says why it takes none
  IoUnit* statement_unit(
      const IoControl& control,
      bool input,
      IoStatus& status);
  // Calls work(bytes, size) for the elements of an array, as many at once as
  // lie one after the other, until it returns false.
  template <typename Work>
  void each_run(const Array& array, Work work) const;
  // the same for one element after the other: work(element)
  template <typename Work>
  void each_element(const Array& array, Work work) const;
  // OPEN, CLOSE, INQUIRE, REWIND, BACKSPACE and ENDFILE
  void file_statement(const s::uint32_t* ip, Op op, s::uint32_t handled);
  // stores a result of the last INQUIRE in the variable of size bytes, or
  // the text of size 0, that ref stands for
  void answer(const s::uint32_t* ip, Ref ref, AN kind, s::uint32_t size);
  void output_array(const s::uint32_t* ip, s::uint32_t index);
  void input_item(
      const s::uint32_t* ip,
      Ref ref,
      TY type,
      s::uint32_t size);
  void input_array(const s::uint32_t* ip, s::uint32_t index);
  void put_array(const s::uint32_t* ip, s::uint32_t index, Slot* at) const;
  Slot copy_address(s::uint32_t index) const;
  // The elements of a dummy must be within its actual argument; SECTION has
  // checked those of a section with gaps.
  void check_extent(const s::uint32_t* ip, s::uint32_t index) const {
    const Array& array = mArrays[index];
    if (not array.strided and array.size != 0 and
        array.count > array.extent / array.size)
      bad_element(ip, index);
  }
  int stop(s::string_view code, int status, bool message = true);
  int end(s::string_view message, int status);
  bool resumed(s::string_view code);

private:
  const Chunk& mChunk;
  s::ostream& mErr;
  const SourceMap* mMap;
  UnitTable mFiles;
  SystemState mSystem;
  // pages of a large array that nothing uses are never touched
  s::unique_ptr<unsigned char, FreeStorage> mStorage;
  s::vector<Slot> mStack;
  s::vector<Unit> mUnits;
  s::vector<Ref> mRefs;
  s::vector<Array> mArrays;
  s::vector<ArrayDim> mDims;       // of all arrays
  s::vector<Buffer> mBuffers;      // by ref
  s::vector<const s::uint32_t*> mReturns;  // of the statement functions
  s::vector<FormatCode> mFormats;  // the last one of each statement whose
                                   // format is in a variable
  s::vector<s::unique_ptr<IoStatement>> mStatements;  // kept for reuse
  s::size_t mOpen = 0;             // of them running
  IoStatement* mStatement = nullptr;       // the innermost of these
  IoControl mControl;
  UnitSpecs mSpecs;                // of the next OPEN, CLOSE or INQUIRE
  Inquiry mInquiry;                // the last one
  const Native* mNatives = natives().data();
  Unit* mUnit = nullptr;           // the active one that waits for no other
  Unit* mReturned = nullptr;
  const s::uint32_t* mNativeIp = nullptr;  // past the NATIVE that runs
  const s::uint32_t* mPollIp = nullptr;    // the HALT in the last POLL
  s::uint64_t mMaxElements;
  s::uint64_t* mTripsLeft;         // nullptr: any number
  TempText mTemps;
  TempText::Mark mElementTemps;    // where those of an element begin
  // of the loop over elements that runs: its rows and, if it has sections,
  // the arrays in the order of its cursors
  Rows mRows;
  s::vector<Layout> mLayouts;
  Slot mLanded = 0;                // where values wait that have to go to
                                   // their array when it ends, or 0
  s::array<ArrayDim, MAX_RANK> mDense;     // of dense_layout()
  Loaded mLoaded;
  s::fexcept_t mExceptions{};      // of the blocks of a session so far
  IoError mLastError = IoError::NONE;      // of the last I/O statement
  bool mTrace;
  bool mExact = false;             // see evaluate
  bool mRunning = false;           // not between the blocks of a session
  // the addresses of refs that stand for nothing (no_ref)
  unsigned char mMissing = 0;
  unsigned char mLost = 0;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_VM_H
