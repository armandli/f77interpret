#ifndef F77INTERPRET_INTERP_VM_H
#define F77INTERPRET_INTERP_VM_H

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include <istream>
#include <memory>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

#include <alias.h>
#include <chunk.h>
#include <exception.h>
#include <format_code.h>
#include <format_output.h>
#include <intrinsics.h>
#include <list_output.h>
#include <record_writer.h>
#include <source_map.h>

namespace f77i {

struct VMOptions {
  // every instruction goes to the error stream before it runs, after the
  // value stack
  bool trace = false;
  // write each output record at once (a terminal)
  bool flush_records = false;
};

// Runs a chunk (ADR-047, ADR-048): a loop over its instructions with one
// value stack and the units' static storage. Storage starts as zero bytes,
// CHARACTER variables as blanks. A unit is never active twice, so what a call
// needs (its Refs, the return address) has a fixed place as well.
struct VM : private NativeEnv {
  // in is read by PAUSE; map names the lines of included files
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

protected:
  // Memory for the texts that expressions make, given back at the end of the
  // statement: up to the mark of the unit's call, since the texts of the
  // statements that wait for it are below.
  struct TempText {
    struct Mark {
      s::size_t block = 0;
      s::size_t used = 0;
    };
    struct Block {
      s::unique_ptr<char[]> data;
      s::size_t size;
    };

    TempText() : blocks() { add_block(4096); }
    char* allocate(s::size_t bytes) {
      if (bytes > blocks[top.block].size - top.used) next_block(bytes);
      char* p = blocks[top.block].data.get() + top.used;
      top.used += bytes;
      return p;
    }
    // keeps one block more than needed, for the next statement
    void release(Mark mark) {
      top = mark;
      if (blocks.size() > mark.block + 2) blocks.resize(mark.block + 2);
    }
    void add_block(s::size_t size) {
      blocks.push_back(Block{s::make_unique_for_overwrite<char[]>(size),
                             size});
    }
    void next_block(s::size_t bytes);

    s::vector<Block> blocks;
    Mark top;               // of the free memory
  };
  struct Free {
    void operator()(void* p) const { s::free(p); }
  };

  // the state of a unit
  struct Unit {
    const s::uint32_t* entry;
    const s::uint32_t* return_ip;     // while active
    Unit* caller;
    Ref* refs;
    Slot result;            // address of the result's cell
    TempText::Mark temps;   // where its own begin
    s::uint32_t params;     // number of refs a call sets
    bool active;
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
  };

  // The storage of an automatic object: as large as it was at most, kept
  // from call to call.
  struct Buffer {
    s::unique_ptr<unsigned char, Free> data;
    s::uint64_t size = 0;
  };

  // What the opcodes before an OUT_BEGIN say about its statement.
  struct OutputControl {
    const FormatCode* format = nullptr;       // list-directed
    char* file = nullptr;     // an internal file; unit 6
    s::size_t record = 0;     // bytes of a record of it
    s::uint64_t records = 0;
    unsigned char* iostat = nullptr;
    s::uint32_t iostat_size = 0;
  };

  // An output statement that is running. A function in its list may run
  // others.
  struct OutputStatement {
    ListOutput list;
    FormatOutput format;
    InternalWriter internal;
    OutputEditor* editor;     // list or format
    unsigned char* iostat;
    s::uint32_t iostat_size;
    s::uint32_t handled;      // HANDLE_*
    bool uses_unit;           // it writes to unit 6
  };

  template <bool TRACE>
  int execute();
  void set_up();
  void initialize(const InitialData& initial);
  void trace(const s::uint32_t* ip, const Slot* top) const;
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
  const s::uint32_t* call(
      Unit& unit,
      const Slot* args,
      s::size_t count,
      const s::uint32_t* ip);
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
  // what BOUND gives for the array index and dimension dim, from 1, or 0
  s::int64_t array_bound(
      const s::uint32_t* ip,
      s::uint32_t index,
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

  // the code offset of label for the assigned GO TO at ip
  s::uint32_t label_target(const s::uint32_t* ip, s::int64_t label) const;

  // output statements (vm_io.cpp)
  const FormatCode& run_time_format(s::string_view text, s::uint32_t site);
  const FormatCode& label_format(
      const s::uint32_t* ip,
      s::uint32_t unit,
      s::int64_t label) const;
  void begin_output(const s::uint32_t* ip, s::uint32_t handled);
  void end_output(const s::uint32_t* ip);
  // the error of the current statement: into IOSTAT=, or the program's
  void output_failed(const s::uint32_t* ip) const;
  void check_output(const s::uint32_t* ip) const {
    if (mOutput->editor->failed()) output_failed(ip);
  }
  void output_array(const s::uint32_t* ip, s::uint32_t index);
  void put_array(const s::uint32_t* ip, s::uint32_t index, Slot* at) const;
  int stop(s::string_view code, int status, bool message = true);
  int end(s::string_view message, int status);
  bool resumed(s::string_view code);

private:
  const Chunk& mChunk;
  s::istream& mIn;
  s::ostream& mErr;
  const SourceMap* mMap;
  UnitWriter mStdout;
  // calloc'ed: pages of a large array that nothing uses are never touched
  s::unique_ptr<unsigned char, Free> mStorage;
  s::vector<Slot> mStack;
  s::vector<Unit> mUnits;
  s::vector<Ref> mRefs;
  s::vector<Array> mArrays;
  s::vector<ArrayDim> mDims;       // of all arrays
  s::vector<Buffer> mBuffers;      // by ref
  s::vector<const s::uint32_t*> mReturns;  // of the statement functions
  s::vector<FormatCode> mFormats;  // the last one of each statement whose
                                   // format is in a variable
  s::vector<s::unique_ptr<OutputStatement>> mStatements;  // kept for reuse
  s::size_t mOpen = 0;             // of them running
  OutputStatement* mOutput = nullptr;      // the innermost of these
  OutputControl mControl;
  const Native* mNatives = natives().data();
  Unit* mUnit = nullptr;           // the active one that waits for no other
  Unit* mReturned = nullptr;
  const s::uint32_t* mNativeIp = nullptr;  // past the NATIVE that runs
  TempText mTemps;
  bool mTrace;
  bool mOutputFailed = false;      // the last statement had an error that
                                   // ERR= takes
  unsigned char mMissing = 0;      // the address of refs without an argument
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_VM_H
