#ifndef F77INTERPRET_INTERP_CHUNK_H
#define F77INTERPRET_INTERP_CHUNK_H

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include <alias.h>
#include <fun_type.h>

namespace f77i {

// A slot of the VM's value stack, raw bits whose meaning the opcode knows
// (ADR-047): INTEGER of any kind sign-extended to 64 bits, LOGICAL 0 or 1,
// REAL*4 in the low 32 bits, REAL*8, COMPLEX*8 as two REAL*4 (real part
// low), the byte offset of a storage cell. COMPLEX*16 takes two slots (real
// part below), a character value too: its address and its length.
using Slot = s::uint64_t;

// The instruction set: F77I_OP(name, operand words, slots popped, slots
// pushed); VARIES where an operand gives the number. Type suffixes: I an
// INTEGER of any kind, I4 one of 4 bytes, R4 R8 C8 C16 as in F77's *n, L
// LOGICAL, S CHARACTER. Storage operands are byte offsets, jump targets
// indexes into Chunk::code.
#define F77I_OPS                                                              \
  /* constants: index into Chunk::constants; offset and length of text */    \
  F77I_OP(CONST_I, 1, 0, 1)                                                   \
  F77I_OP(CONST_L, 1, 0, 1)                                                   \
  F77I_OP(CONST_R4, 1, 0, 1)                                                  \
  F77I_OP(CONST_R8, 1, 0, 1)                                                  \
  F77I_OP(CONST_C8, 1, 0, 1)                                                  \
  F77I_OP(CONST_S, 2, 0, 2)                                                   \
  /* scalars and array elements at a constant offset */                       \
  F77I_OP(LOAD_I1, 1, 0, 1)                                                   \
  F77I_OP(LOAD_I2, 1, 0, 1)                                                   \
  F77I_OP(LOAD_I4, 1, 0, 1)                                                   \
  F77I_OP(LOAD_R4, 1, 0, 1)                                                   \
  F77I_OP(LOAD_8, 1, 0, 1)                                                    \
  F77I_OP(LOAD_16, 1, 0, 2)                                                   \
  F77I_OP(STORE_1, 1, 1, 0)                                                   \
  F77I_OP(STORE_2, 1, 1, 0)                                                   \
  F77I_OP(STORE_4, 1, 1, 0)                                                   \
  F77I_OP(STORE_8, 1, 1, 0)                                                   \
  F77I_OP(STORE_16, 1, 2, 0)                                                  \
  /* subscripts to the offset of an element: index into Chunk::arrays */      \
  F77I_OP(ELEM1, 1, 1, 1)                                                     \
  F77I_OP(ELEM2, 1, 2, 1)                                                     \
  F77I_OP(ELEM, 1, VARIES, 1)                                                 \
  /* the same at the offset on top of the stack */                            \
  F77I_OP(LOADX_I1, 0, 1, 1)                                                  \
  F77I_OP(LOADX_I2, 0, 1, 1)                                                  \
  F77I_OP(LOADX_I4, 0, 1, 1)                                                  \
  F77I_OP(LOADX_R4, 0, 1, 1)                                                  \
  F77I_OP(LOADX_8, 0, 1, 1)                                                   \
  F77I_OP(LOADX_16, 0, 1, 2)                                                  \
  F77I_OP(STOREX_1, 0, 2, 0)                                                  \
  F77I_OP(STOREX_2, 0, 2, 0)                                                  \
  F77I_OP(STOREX_4, 0, 2, 0)                                                  \
  F77I_OP(STOREX_8, 0, 2, 0)                                                  \
  F77I_OP(STOREX_16, 0, 3, 0)                                                 \
  /* CHARACTER: references to storage; the bounds given of a substring       \
     (SUBSTR_* bits) and the index of its variable's name */                  \
  F77I_OP(REF_S, 2, 0, 2)                                                     \
  F77I_OP(REFX_S, 1, 1, 2)                                                    \
  F77I_OP(SUBSTR, 2, VARIES, 2)                                               \
  F77I_OP(CONCAT, 1, VARIES, 2)                                               \
  F77I_OP(COMPARE_S, 0, 4, 1)                                                 \
  F77I_OP(STORE_S, 0, 4, 0)                                                   \
  F77I_OP(FREE_TEMPS, 0, 0, 0)                                                \
  /* arithmetic; SEXT_n wraps a 64-bit INTEGER to n bytes */                  \
  F77I_OP(ADD_I4, 0, 2, 1)                                                    \
  F77I_OP(SUB_I4, 0, 2, 1)                                                    \
  F77I_OP(MUL_I4, 0, 2, 1)                                                    \
  F77I_OP(ADD_I, 0, 2, 1)                                                     \
  F77I_OP(SUB_I, 0, 2, 1)                                                     \
  F77I_OP(MUL_I, 0, 2, 1)                                                     \
  F77I_OP(DIV_I, 0, 2, 1)                                                     \
  F77I_OP(POW_I, 0, 2, 1)                                                     \
  F77I_OP(NEG_I, 0, 1, 1)                                                     \
  F77I_OP(SEXT_1, 0, 1, 1)                                                    \
  F77I_OP(SEXT_2, 0, 1, 1)                                                    \
  F77I_OP(SEXT_4, 0, 1, 1)                                                    \
  F77I_OP(ADD_R4, 0, 2, 1)                                                    \
  F77I_OP(SUB_R4, 0, 2, 1)                                                    \
  F77I_OP(MUL_R4, 0, 2, 1)                                                    \
  F77I_OP(DIV_R4, 0, 2, 1)                                                    \
  F77I_OP(POW_R4, 0, 2, 1)                                                    \
  F77I_OP(NEG_R4, 0, 1, 1)                                                    \
  F77I_OP(ADD_R8, 0, 2, 1)                                                    \
  F77I_OP(SUB_R8, 0, 2, 1)                                                    \
  F77I_OP(MUL_R8, 0, 2, 1)                                                    \
  F77I_OP(DIV_R8, 0, 2, 1)                                                    \
  F77I_OP(POW_R8, 0, 2, 1)                                                    \
  F77I_OP(NEG_R8, 0, 1, 1)                                                    \
  F77I_OP(ADD_C8, 0, 2, 1)                                                    \
  F77I_OP(SUB_C8, 0, 2, 1)                                                    \
  F77I_OP(MUL_C8, 0, 2, 1)                                                    \
  F77I_OP(DIV_C8, 0, 2, 1)                                                    \
  F77I_OP(POW_C8, 0, 2, 1)                                                    \
  F77I_OP(NEG_C8, 0, 1, 1)                                                    \
  F77I_OP(ADD_C16, 0, 4, 2)                                                   \
  F77I_OP(SUB_C16, 0, 4, 2)                                                   \
  F77I_OP(MUL_C16, 0, 4, 2)                                                   \
  F77I_OP(DIV_C16, 0, 4, 2)                                                   \
  F77I_OP(POW_C16, 0, 4, 2)                                                   \
  F77I_OP(NEG_C16, 0, 2, 2)                                                   \
  /* to an INTEGER power: operand 1 for an INTEGER*8 exponent; for C8 and    \
     C16 for a constant one from -1 to 2, which gfortran expands */           \
  F77I_OP(POWI_R4, 1, 2, 1)                                                   \
  F77I_OP(POWI_R8, 1, 2, 1)                                                   \
  F77I_OP(POWI_C8, 1, 2, 1)                                                   \
  F77I_OP(POWI_C16, 1, 3, 2)                                                  \
  /* conversions; *_L is "not zero" */                                        \
  F77I_OP(I_TO_L, 0, 1, 1)                                                    \
  F77I_OP(I_TO_R4, 0, 1, 1)                                                   \
  F77I_OP(I_TO_R8, 0, 1, 1)                                                   \
  F77I_OP(R4_TO_I4, 0, 1, 1)                                                  \
  F77I_OP(R4_TO_I8, 0, 1, 1)                                                  \
  F77I_OP(R8_TO_I4, 0, 1, 1)                                                  \
  F77I_OP(R8_TO_I8, 0, 1, 1)                                                  \
  F77I_OP(R4_TO_R8, 0, 1, 1)                                                  \
  F77I_OP(R8_TO_R4, 0, 1, 1)                                                  \
  F77I_OP(R4_TO_C8, 0, 1, 1)                                                  \
  F77I_OP(C8_TO_R4, 0, 1, 1)                                                  \
  F77I_OP(C8_TO_C16, 0, 1, 2)                                                 \
  F77I_OP(C16_TO_C8, 0, 2, 1)                                                 \
  F77I_OP(C16_TO_R8, 0, 2, 1)                                                 \
  /* comparisons; EQ_I and NE_I are also .EQV. and .NEQV. */                  \
  F77I_OP(EQ_I, 0, 2, 1)                                                      \
  F77I_OP(NE_I, 0, 2, 1)                                                      \
  F77I_OP(LT_I, 0, 2, 1)                                                      \
  F77I_OP(LE_I, 0, 2, 1)                                                      \
  F77I_OP(GT_I, 0, 2, 1)                                                      \
  F77I_OP(GE_I, 0, 2, 1)                                                      \
  F77I_OP(EQ_R4, 0, 2, 1)                                                     \
  F77I_OP(NE_R4, 0, 2, 1)                                                     \
  F77I_OP(LT_R4, 0, 2, 1)                                                     \
  F77I_OP(LE_R4, 0, 2, 1)                                                     \
  F77I_OP(GT_R4, 0, 2, 1)                                                     \
  F77I_OP(GE_R4, 0, 2, 1)                                                     \
  F77I_OP(EQ_R8, 0, 2, 1)                                                     \
  F77I_OP(NE_R8, 0, 2, 1)                                                     \
  F77I_OP(LT_R8, 0, 2, 1)                                                     \
  F77I_OP(LE_R8, 0, 2, 1)                                                     \
  F77I_OP(GT_R8, 0, 2, 1)                                                     \
  F77I_OP(GE_R8, 0, 2, 1)                                                     \
  F77I_OP(EQ_C8, 0, 2, 1)                                                     \
  F77I_OP(NE_C8, 0, 2, 1)                                                     \
  F77I_OP(EQ_C16, 0, 4, 1)                                                    \
  F77I_OP(NE_C16, 0, 4, 1)                                                    \
  F77I_OP(NOT, 0, 1, 1)                                                       \
  /* AND, OR: jump and leave the top when it decides, else pop it */          \
  F77I_OP(AND, 1, 1, 0)                                                       \
  F77I_OP(OR, 1, 1, 0)                                                        \
  F77I_OP(JUMP, 1, 0, 0)                                                      \
  F77I_OP(JUMP_TRUE, 1, 1, 0)                                                 \
  F77I_OP(JUMP_FALSE, 1, 1, 0)                                                \
  /* targets for a negative, zero and positive value */                       \
  F77I_OP(SIGN_JUMP_I, 3, 1, 0)                                               \
  F77I_OP(SIGN_JUMP_R4, 3, 1, 0)                                              \
  F77I_OP(SIGN_JUMP_R8, 3, 1, 0)                                              \
  /* number of targets, then the targets */                                   \
  F77I_OP(JUMP_TABLE, VARIES, 1, 0)                                           \
  /* index into Chunk::label_lists or NO_LIST, the position of the           \
     statement (LabelTarget) */                                               \
  F77I_OP(JUMP_LABEL, 2, 1, 0)                                                \
  /* DO: pops first, last and step. Operands: the variable, two hidden       \
     cells of 8 bytes (iterations left, step), the target past the loop, or  \
     for NEXT the start of its body; for I the size of the variable. */       \
  F77I_OP(DO_I, 4, 3, 0)                                                      \
  F77I_OP(DO_R4, 3, 3, 0)                                                     \
  F77I_OP(DO_R8, 3, 3, 0)                                                     \
  F77I_OP(NEXT_I, 4, 0, 0)                                                    \
  F77I_OP(NEXT_I4, 3, 0, 0)                                                   \
  F77I_OP(NEXT_R4, 3, 0, 0)                                                   \
  F77I_OP(NEXT_R8, 3, 0, 0)                                                   \
  /* list-directed output; I and L take the size of the kind, ARRAY an       \
     index into Chunk::arrays */                                              \
  F77I_OP(UNIT, 0, 1, 0)                                                      \
  F77I_OP(OUT_BEGIN, 0, 0, 0)                                                 \
  F77I_OP(OUT_I, 1, 1, 0)                                                     \
  F77I_OP(OUT_L, 0, 1, 0)                                                     \
  F77I_OP(OUT_R4, 0, 1, 0)                                                    \
  F77I_OP(OUT_R8, 0, 1, 0)                                                    \
  F77I_OP(OUT_C8, 0, 1, 0)                                                    \
  F77I_OP(OUT_C16, 0, 2, 0)                                                   \
  F77I_OP(OUT_S, 0, 2, 0)                                                     \
  F77I_OP(OUT_ARRAY, 1, 0, 0)                                                 \
  F77I_OP(OUT_END, 0, 0, 0)                                                   \
  /* END and STOP */                                                          \
  F77I_OP(HALT, 0, 0, 0)                                                      \
  F77I_OP(STOP, 0, 0, 0)                                                      \
  F77I_OP(STOP_I, 0, 1, 0)                                                    \
  F77I_OP(STOP_S, 0, 2, 0)                                                    \
  F77I_OP(PAUSE, 0, 0, 0)                                                     \
  F77I_OP(PAUSE_I, 0, 1, 0)                                                   \
  F77I_OP(PAUSE_S, 0, 2, 0)

enum class Op : s::uint32_t {
#define F77I_OP(name, operands, pops, pushes) name,
  F77I_OPS
#undef F77I_OP
};

constexpr int VARIES = -1;

struct OpInfo {
  s::string_view name;
  int operands;
  int pops;
  int pushes;
};
const OpInfo& op_info(Op op);

// SUBSTR's first operand: which bounds are on the stack
constexpr s::uint32_t SUBSTR_FIRST = 1;
constexpr s::uint32_t SUBSTR_LAST = 2;

struct ArrayDim {
  s::int64_t lower;
  s::int64_t upper;
  s::uint64_t stride;   // bytes between elements along this dimension
};

// An array of the unit, column-major from the byte offset base.
struct ArrayDesc {
  s::string name;
  s::vector<ArrayDim> dims;
  s::uint64_t count;    // elements
  FunType type;         // of an element
  s::uint32_t base;
};

// A scalar's or array's storage: its name in the disassembly; CHARACTER
// storage starts as blanks, all other as zero bytes.
struct Variable {
  s::string name;
  s::uint64_t size;     // bytes
  FunType type;
  s::uint32_t offset;
};

// Where an assigned GO TO goes for a label. Statement bodies are numbered
// intervals: the entry holds for a GO TO whose position is within
// [enter, exit). A label that ends several DO loops has an entry for each.
struct LabelTarget {
  int label;
  s::uint32_t target;
  s::uint32_t enter;
  s::uint32_t exit;
};

// The compiled main program: the boundary between compiler and VM. Holds no
// references into the source or the AST.
struct Chunk {
  // code from offset start on, up to the next run's, is of one line
  struct LineRun {
    s::uint32_t start;
    int line;           // 1-based physical line, see SourceMap
  };

  // the GO TO has no list of labels
  static constexpr s::uint32_t NO_LIST = UINT32_MAX;

  int line_at(s::size_t offset) const {
    auto after = s::upper_bound(
        lines.begin(), lines.end(), offset,
        [](s::size_t at, const LineRun& run) { return at < run.start; });
    return after == lines.begin() ? 0 : (after - 1)->line;
  }

  // an opcode is one word, so is each of its operands
  s::vector<s::uint32_t> code;
  s::vector<Slot> constants;
  s::string text;                  // characters of CHARACTER constants
  s::vector<ArrayDesc> arrays;
  s::vector<Variable> variables;   // by increasing offset
  s::vector<s::string> names;      // of substring targets, for messages
  s::vector<LabelTarget> labels;   // assigned ones, by label, then enter
  s::vector<s::vector<int>> label_lists;     // of assigned GO TOs, sorted
  s::vector<LineRun> lines;        // by increasing start
  s::uint64_t storage_size = 0;    // bytes of static storage
  s::size_t stack_size = 0;        // most slots in use
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_CHUNK_H
