#ifndef F77INTERPRET_INTERP_DISASSEMBLER_H
#define F77INTERPRET_INTERP_DISASSEMBLER_H

#include <cstddef>

#include <ostream>

#include <alias.h>
#include <chunk.h>

namespace f77i {

// Prints a chunk's code, one instruction per line: its offset, its source
// line ('|' when it is the one before's), its name, its operands and what
// they stand for.
struct Disassembler {
  explicit Disassembler(const Chunk& chunk) : mChunk(chunk) {}

  // from: only what was added since, for a session
  s::ostream& print(s::ostream& out, const Chunk::Extent& from = {}) const;
  // prints the instruction at offset and returns the offset of the next
  s::size_t print_instruction(s::ostream& out, s::size_t offset) const;

protected:
  void print_initial(s::ostream& out, const InitialData& initial) const;
  void print_operands(s::ostream& out, s::size_t offset) const;
  // the name of the variable whose storage holds offset
  s::string storage_name(s::uint32_t offset) const;

private:
  const Chunk& mChunk;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_DISASSEMBLER_H
