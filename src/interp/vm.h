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
#include <list_output.h>
#include <source_map.h>

namespace f77i {

struct VMOptions {
  // every instruction goes to the error stream before it runs, after the
  // value stack
  bool trace = false;
  // write each output record at once (a terminal)
  bool flush_records = false;
};

// Runs a chunk (ADR-047): a loop over its instructions with one value stack
// and the unit's static storage. Storage starts as zero bytes, CHARACTER
// variables as blanks.
struct VM {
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
  // Memory for the strings // makes, given back all at once at the end of
  // the statement.
  struct TempText {
    char* allocate(s::size_t size);
    // keeps the last block, which is the largest
    void clear() {
      if (blocks.size() > 1) blocks.erase(blocks.begin(), blocks.end() - 1);
      used = 0;
    }

    s::vector<s::unique_ptr<char[]>> blocks;
    s::size_t size = 0;     // of the last block
    s::size_t used = 0;     // of the last block
  };
  struct Free {
    void operator()(void* p) const { s::free(p); }
  };

  template <bool TRACE>
  int execute();
  void trace(const s::uint32_t* ip, const Slot* top) const;
  // ip is within the failing instruction, or just past it
  [[noreturn]] void fail(
      const s::uint32_t* ip,
      const s::string& message) const
  {
    auto offset = static_cast<s::size_t>(ip - mChunk.code.data());
    int line = mChunk.line_at(offset == 0 ? 0 : offset - 1);
    throw execution_error(line_text(mMap, line) + ": " + message);
  }
  [[noreturn]] void bad_index(
      const s::uint32_t* ip,
      const ArrayDesc& array,
      s::size_t dim,
      s::int64_t index) const
  {
    const ArrayDim& d = array.dims[dim];
    fail(ip, "subscript " + s::to_string(index) + " of dimension " +
         s::to_string(dim + 1) + " of the array '" + array.name +
         "' is outside its bounds " + s::to_string(d.lower) + ":" +
         s::to_string(d.upper));
  }
  // the code offset of label for the assigned GO TO at ip
  s::uint32_t label_target(const s::uint32_t* ip, s::int64_t label) const;
  void output_array(const ArrayDesc& array);
  int stop(s::string_view code, int status, bool message = true);
  bool resumed(s::string_view code);

private:
  const Chunk& mChunk;
  s::istream& mIn;
  s::ostream& mErr;
  const SourceMap* mMap;
  ListOutput mOutput;
  // calloc'ed: pages of a large array that nothing uses are never touched
  s::unique_ptr<unsigned char, Free> mStorage;
  s::vector<Slot> mStack;
  TempText mTemps;
  bool mTrace;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_VM_H
