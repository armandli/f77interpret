#ifndef F77INTERPRET_INTERP_CHUNK_H
#define F77INTERPRET_INTERP_CHUNK_H

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <alias.h>
#include <constant_array.h>
#include <format_code.h>
#include <fun_type.h>

namespace f77i {

// A slot of the VM's value stack, raw bits whose meaning the opcode knows
// (ADR-047): INTEGER of any kind sign-extended to 64 bits, LOGICAL 0 or 1,
// REAL*4 in the low 32 bits, REAL*8, COMPLEX*8 as two REAL*4 (real part
// low), the address of a storage cell. COMPLEX*16 takes two slots (real
// part below), a character value too: its address and its length. So does a
// Ref.
using Slot = s::uint64_t;

// The instruction set: F77I_OP(name, operand words, slots popped, slots
// pushed); VARIES where an operand gives the number. Type suffixes: I an
// INTEGER of any kind, I4 one of 4 bytes, R4 R8 C8 C16 as in F77's *n, L
// LOGICAL, S CHARACTER. Storage operands are byte offsets, jump targets
// indexes into Chunk::code, refs indexes into Chunk::refs. An opcode whose
// INTEGER result can wrap around needs a case in exceeded_size (exact.h), as
// test/exact_test.cpp checks.
#define F77I_OPS                                                              \
  /* constants: index into Chunk::constants; offset and length of text */     \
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
  /* the same through a ref: scalar dummy arguments */                        \
  F77I_OP(LOADA_I1, 1, 0, 1)                                                  \
  F77I_OP(LOADA_I2, 1, 0, 1)                                                  \
  F77I_OP(LOADA_I4, 1, 0, 1)                                                  \
  F77I_OP(LOADA_R4, 1, 0, 1)                                                  \
  F77I_OP(LOADA_8, 1, 0, 1)                                                   \
  F77I_OP(LOADA_16, 1, 0, 2)                                                  \
  F77I_OP(STOREA_1, 1, 1, 0)                                                  \
  F77I_OP(STOREA_2, 1, 1, 0)                                                  \
  F77I_OP(STOREA_4, 1, 1, 0)                                                  \
  F77I_OP(STOREA_8, 1, 1, 0)                                                  \
  F77I_OP(STOREA_16, 1, 2, 0)                                                 \
  /* subscripts to the address of an element: index into Chunk::arrays */     \
  F77I_OP(ELEM1, 1, 1, 1)                                                     \
  F77I_OP(ELEM2, 1, 2, 1)                                                     \
  F77I_OP(ELEM, 1, VARIES, 1)                                                 \
  /* the same at the address on top of the stack */                           \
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
  /* CHARACTER: references to storage; the bounds given of a substring        \
     (SUBSTR_* bits) and the index of its variable's name */                  \
  F77I_OP(REF_S, 2, 0, 2)                                                     \
  F77I_OP(REFX_S, 1, 1, 2)                                                    \
  F77I_OP(REFA_S, 1, 0, 2)                                                    \
  F77I_OP(REFAX_S, 1, 1, 2)                                                   \
  /* the text of a Ref on the stack */                                        \
  F77I_OP(REF_TEXT, 0, 2, 2)                                                  \
  F77I_OP(SUBSTR, 2, VARIES, 2)                                               \
  F77I_OP(CONCAT, 1, VARIES, 2)                                               \
  F77I_OP(COMPARE_S, 0, 4, 1)                                                 \
  F77I_OP(STORE_S, 0, 4, 0)                                                   \
  /* before each statement of a program that has procedures as handlers of    \
     signals: runs those of the signals that have come; the operand is a      \
     HALT, to which they return. HANDLER pops the Ref of a procedure and      \
     pushes its number for SIGNAL and ALARM */                                \
  F77I_OP(POLL, 1, 0, 0)                                                      \
  F77I_OP(HANDLER, 0, 2, 1)                                                   \
  F77I_OP(FREE_TEMPS, 0, 0, 0)                                                \
  /* a copy of the text with the length on top of the stack */                \
  F77I_OP(FIT_S, 0, 3, 2)                                                     \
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
  /* to an INTEGER power: operand 1 for an INTEGER*8 exponent; for C8 and     \
     C16 for a constant one from -1 to 2, which gfortran expands */           \
  F77I_OP(POWI_R4, 1, 2, 1)                                                   \
  F77I_OP(POWI_R8, 1, 2, 1)                                                   \
  F77I_OP(POWI_C8, 1, 2, 1)                                                   \
  F77I_OP(POWI_C16, 1, 3, 2)                                                  \
  /* intrinsic functions (ADR-050): those used most, then any other by its    \
     index into natives() */                                                  \
  F77I_OP(MOD_I, 0, 2, 1)                                                     \
  F77I_OP(ABS_I4, 0, 1, 1)                                                    \
  F77I_OP(ABS_R4, 0, 1, 1)                                                    \
  F77I_OP(ABS_R8, 0, 1, 1)                                                    \
  F77I_OP(SQRT_R4, 0, 1, 1)                                                   \
  F77I_OP(SQRT_R8, 0, 1, 1)                                                   \
  F77I_OP(MAX_I, 0, 2, 1)                                                     \
  F77I_OP(MIN_I, 0, 2, 1)                                                     \
  F77I_OP(MAX_R4, 0, 2, 1)                                                    \
  F77I_OP(MIN_R4, 0, 2, 1)                                                    \
  F77I_OP(MAX_R8, 0, 2, 1)                                                    \
  F77I_OP(MIN_R8, 0, 2, 1)                                                    \
  F77I_OP(AND_I, 0, 2, 1)                                                     \
  F77I_OP(OR_I, 0, 2, 1)                                                      \
  F77I_OP(XOR_I, 0, 2, 1)                                                     \
  F77I_OP(NATIVE, 1, VARIES, 0)                                               \
  /* pops a value that nothing uses */                                        \
  F77I_OP(DROP, 0, 1, 0)                                                      \
  /* index into Chunk::arrays: BOUND what (BOUND_*), pops the dimension, 0    \
     for all; ARRAY_DATA pushes the address and the number of elements */     \
  F77I_OP(BOUND, 2, 1, 1)                                                     \
  F77I_OP(ARRAY_DATA, 1, 0, 2)                                                \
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
  /* index into Chunk::label_lists or NO_LIST, the position of the            \
     statement (LabelTarget) */                                               \
  F77I_OP(JUMP_LABEL, 2, 1, 0)                                                \
  /* DO: pops first, last and step. Operands: the variable, two hidden        \
     cells of 8 bytes (iterations left, step), the target past the loop, or   \
     for NEXT the start of its body; for I the size of the variable. */       \
  F77I_OP(DO_I, 4, 3, 0)                                                      \
  F77I_OP(DO_R4, 3, 3, 0)                                                     \
  F77I_OP(DO_R8, 3, 3, 0)                                                     \
  F77I_OP(NEXT_I, 4, 0, 0)                                                    \
  F77I_OP(NEXT_I4, 3, 0, 0)                                                   \
  F77I_OP(NEXT_R4, 3, 0, 0)                                                   \
  F77I_OP(NEXT_R8, 3, 0, 0)                                                   \
  /* What the next I/O statement takes (ADR-051, ADR-052). The unit: its      \
     number, or an internal file, one text or the index of an array of        \
     records; REC= its number; UNFORMATTED that there is no format. IOSTAT    \
     the variable a Ref stands for and its size. SPEC the text of a specifier \
     of OPEN, CLOSE or INQUIRE (SP), RECL a number. The format: index into    \
     Chunk::formats; a text, a Ref or an array that holds it, which take the  \
     number of their statement among those with such formats; or an assigned  \
     label, the operand being the unit. */                                    \
  F77I_OP(UNIT, 0, 1, 0)                                                      \
  F77I_OP(INTERNAL, 0, 2, 0)                                                  \
  F77I_OP(INTERNAL_ARRAY, 1, 0, 0)                                            \
  F77I_OP(IOSTAT, 1, 2, 0)                                                    \
  F77I_OP(SPEC, 1, 2, 0)                                                      \
  F77I_OP(REC, 0, 1, 0)                                                       \
  F77I_OP(RECL, 0, 1, 0)                                                      \
  F77I_OP(UNFORMATTED, 0, 0, 0)                                               \
  F77I_OP(FORMAT, 1, 0, 0)                                                    \
  F77I_OP(FORMAT_TEXT, 1, 2, 0)                                               \
  F77I_OP(FORMAT_REF, 1, 2, 0)                                                \
  F77I_OP(FORMAT_ARRAY, 2, 0, 0)                                              \
  F77I_OP(FORMAT_LABEL, 1, 1, 0)                                              \
  /* output: the errors the statement handles (HANDLE_*); I and L take the    \
     size of the kind, ARRAY an index into Chunk::arrays, REF the bytes a Ref \
     stands for (unformatted) */                                              \
  F77I_OP(OUT_BEGIN, 1, 0, 0)                                                 \
  F77I_OP(OUT_I, 1, 1, 0)                                                     \
  F77I_OP(OUT_L, 1, 1, 0)                                                     \
  F77I_OP(OUT_R4, 0, 1, 0)                                                    \
  F77I_OP(OUT_R8, 0, 1, 0)                                                    \
  F77I_OP(OUT_C8, 0, 1, 0)                                                    \
  F77I_OP(OUT_C16, 0, 2, 0)                                                   \
  F77I_OP(OUT_S, 0, 2, 0)                                                     \
  F77I_OP(OUT_ARRAY, 1, 0, 0)                                                 \
  F77I_OP(OUT_REF, 1, 2, 0)                                                   \
  F77I_OP(OUT_END, 0, 0, 0)                                                   \
  /* input: IN_ITEM the type and size of what the Ref it pops stands for,     \
     size 0 for CHARACTER, whose length the Ref has */                        \
  F77I_OP(IN_BEGIN, 1, 0, 0)                                                  \
  F77I_OP(IN_ITEM, 2, 2, 0)                                                   \
  F77I_OP(IN_ARRAY, 1, 0, 0)                                                  \
  F77I_OP(IN_END, 0, 0, 0)                                                    \
  /* leaves an implied DO of a statement that handles an error it had */      \
  F77I_OP(JUMP_FAILED, 1, 0, 0)                                               \
  /* the other file statements: the errors each handles */                    \
  F77I_OP(OPEN, 1, 0, 0)                                                      \
  F77I_OP(CLOSE, 1, 0, 0)                                                     \
  F77I_OP(REWIND, 1, 0, 0)                                                    \
  F77I_OP(BACKSPACE, 1, 0, 0)                                                 \
  F77I_OP(ENDFILE, 1, 0, 0)                                                   \
  /* INQUIRE by UNIT, or by the FILE of SPEC; ANSWER stores one of its        \
     results: the specifier (AN) and the size of what the Ref it pops stands  \
     for, 0 for CHARACTER */                                                  \
  F77I_OP(INQUIRE, 1, 0, 0)                                                   \
  F77I_OP(INQUIRE_FILE, 1, 0, 0)                                              \
  F77I_OP(ANSWER, 2, 2, 0)                                                    \
  /* go to the ERR= label if the last statement had an error, to the END=     \
     label if it found the end of the file */                                 \
  F77I_OP(JUMP_ERROR, 1, 0, 0)                                                \
  F77I_OP(JUMP_END, 1, 0, 0)                                                  \
  /* Actual arguments: each leaves a Ref. ARG_CELL offset, bytes to the end   \
     of the variable, CHARACTER length; ARG_REF passes a dummy on; ARG_ELEM   \
     the element at the address on the stack; ARG_SUBSTR as SUBSTR, of a Ref; \
     ARG_TEXT a copy of a text, ARG_COPY one of the data of a Ref; ARG_UNIT a \
     procedure, pops the length of its result. */                             \
  F77I_OP(ARG_CELL, 3, 0, 2)                                                  \
  F77I_OP(ARG_REF, 1, 0, 2)                                                   \
  F77I_OP(ARG_ELEM, 1, 1, 2)                                                  \
  F77I_OP(ARG_SUBSTR, 2, VARIES, 2)                                           \
  F77I_OP(ARG_TEXT, 0, 2, 2)                                                  \
  F77I_OP(ARG_COPY, 0, 2, 2)                                                  \
  F77I_OP(ARG_UNIT, 1, 1, 2)                                                  \
  /* pops a length, pushes a blank text of it and a Ref to that for the       \
     result of a CHARACTER function; the text has at least as many characters \
     as the operand, which other results of the function may store */         \
  F77I_OP(RESULT_S, 1, 1, 4)                                                  \
  /* Calls: index into Chunk::units, or the ref of a dummy procedure, number  \
     of Refs on the stack; CALL_REF also the type and size expected of the    \
     result. RESULT_X gives the address of the result of the unit that        \
     returned last. */                                                        \
  F77I_OP(CALL, 2, VARIES, 0)                                                 \
  F77I_OP(CALL_REF, 4, VARIES, 0)                                             \
  F77I_OP(RESULT_X, 0, 0, 1)                                                  \
  F77I_OP(RETURN, 0, 0, 0)                                                    \
  /* alternate returns: SET_INDEX that of the next RETURN, 0 for a plain one, \
     RETURN_INDEX pushes the one of the unit that returned last */            \
  F77I_OP(SET_INDEX, 0, 1, 0)                                                 \
  F77I_OP(RETURN_INDEX, 0, 0, 1)                                              \
  /* a statement function, index into Chunk::functions; its value stays on    \
     the stack */                                                             \
  F77I_OP(CALL_FUNC, 1, 0, 0)                                                 \
  F77I_OP(RETURN_FUNC, 1, 0, 0)                                               \
  /* On entry to a unit: SET_LENGTH the CHARACTER length of a ref; SET_TEXT   \
     makes a ref a text; ALLOCATE the storage of an automatic CHARACTER       \
     variable; SHAPE pops the bounds of an array and does what BIND does,     \
     which finds its data. LENGTH pushes the length of a ref. */              \
  F77I_OP(LENGTH, 1, 0, 1)                                                    \
  F77I_OP(SET_LENGTH, 1, 1, 0)                                                \
  F77I_OP(SET_TEXT, 1, 2, 0)                                                  \
  F77I_OP(ALLOCATE, 1, 0, 0)                                                  \
  F77I_OP(SHAPE, 1, VARIES, 0)                                                \
  F77I_OP(BIND, 1, 0, 0)                                                      \
  /* The same for a unit with ENTRYs: CLEAR takes everything from the refs of \
     its body and the arrays they stand for; COPY_REF gives an argument, a    \
     ref, to so many refs from the second operand on; LOSE_REF is for a name  \
     whose length or bounds need a dummy without an argument */               \
  F77I_OP(CLEAR, 1, 0, 0)                                                     \
  F77I_OP(COPY_REF, 3, 0, 0)                                                  \
  F77I_OP(LOSE_REF, 1, 0, 0)                                                  \
  /* Array expressions, evaluated an element at a time (ADR-059). FILL stores \
     the value in a hidden cell, or the text it refers to, in all elements of \
     an array; COPY one array in another. ELEMENTS begins a loop: the number  \
     of its other operands; the hidden cells (ElementCells); the array that   \
     gets the values, or NO_ARRAY; the target past the loop; the arrays the   \
     elements are of, which must have one shape. The length of a temporary    \
     array of texts has been set. NEXT_ELEMENTS: the cell of the count, the   \
     first cursor to step, the number of those, whether the element made      \
     temporary texts, the start of the body. STEP a cursor. END_ELEMENTS: the \
     array that got the values, its cursor. */                                \
  F77I_OP(FILL, 2, 0, 0)                                                      \
  F77I_OP(COPY, 2, 0, 0)                                                      \
  F77I_OP(ELEMENTS, VARIES, 0, 0)                                             \
  F77I_OP(NEXT_ELEMENTS, 5, 0, 0)                                             \
  F77I_OP(STEP, 1, 0, 0)                                                      \
  F77I_OP(END_ELEMENTS, 2, 0, 0)                                              \
  /* An array section (ADR-061): it, its array, the dimensions along which it   \
     goes and those of them with a first and a last subscript and a step on    \
     the stack, bit i for the dimension i. SECTION_AT goes on with the        \
     subscripts of the other dimensions and the bounds of a substring of each \
     element (SUBSTR_* bits, index of the array's name). GATHER copies the    \
     elements to where they lie one after the other, which its ref stands for \
     then: if they do not already, or always; SCATTER copies those that       \
     GATHER copied back. SECTION_LIST takes the place of SECTION_AT if there  \
     are arrays as subscripts (ADR-065): the number of its other operands,    \
     those of SECTION_AT, the dimensions with an array and these arrays; then \
     GATHER always copies, and what stores in the section finds the places of \
     its elements when all values are there. */                               \
  F77I_OP(SECTION, 6, VARIES, 0)                                              \
  F77I_OP(SECTION_AT, 5, VARIES, 0)                                           \
  F77I_OP(GATHER, 2, 0, 0)                                                    \
  F77I_OP(SCATTER, 1, 0, 0)                                                   \
  F77I_OP(SECTION_LIST, VARIES, VARIES, 0)                                    \
  /* PRODUCE computes the value of an intrinsic function that is an array     \
     (ADR-060): the function (IF), the temporary array that gets it, the      \
     index of a native, PRODUCE_* bits, the arrays that are its arguments, or \
     NO_ARRAY; pops product_slots() slots with the others */                  \
  F77I_OP(PRODUCE, 8, VARIES, 0)                                              \
  /* The value of an array constructor (ADR-063), a temporary array: BUILD    \
     begins it, BUILT ends it, their first operand. In between APPEND adds a  \
     value of its type, APPEND_S a text, APPEND_ARRAY the elements of the     \
     second array. The last operand of these and of BUILD: a type is given,   \
     to whose length texts are cut or padded; else all must have that of the  \
     first one. The loop of an implied DO: MARK notes in hidden cells which   \
     temporary texts there are, FREE_TRIP gives back those after them; both   \
     name the array, too. The last operand of MARK: the elements of each trip \
     if they are as many, else 0; it reserves memory for those of all trips,  \
     whose limits are on the stack for the DO_I after it */                   \
  F77I_OP(BUILD, 2, 0, 0)                                                     \
  F77I_OP(APPEND, 1, VARIES, 0)                                               \
  F77I_OP(APPEND_S, 2, 2, 0)                                                  \
  F77I_OP(APPEND_ARRAY, 3, 0, 0)                                              \
  F77I_OP(BUILT, 1, 0, 0)                                                     \
  F77I_OP(MARK, 3, 0, 0)                                                      \
  F77I_OP(FREE_TRIP, 2, 0, 0)                                                 \
  /* CALL FLUSH (pops the unit, negative: all), EXIT (the status), ABORT;     \
     END and STOP; SUSPEND ends an input block of a session */                \
  F77I_OP(FLUSH, 0, 1, 0)                                                     \
  F77I_OP(EXIT, 0, 1, 0)                                                      \
  F77I_OP(ABORT, 0, 0, 0)                                                     \
  F77I_OP(HALT, 0, 0, 0)                                                      \
  F77I_OP(SUSPEND, 0, 0, 0)                                                   \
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
// whether the first operand is an offset in the static storage
bool names_storage(Op op);

// SUBSTR's first operand: which bounds are on the stack
constexpr s::uint32_t SUBSTR_FIRST = 1;
constexpr s::uint32_t SUBSTR_LAST = 2;

// BOUND's second operand: SIZE, LBOUND or UBOUND, or LBOUND of an expression
// with the shape of the array; SIZE of the dimension 0 is that of the array,
// EXTENT is SIZE of a dimension that must be one of the array's
constexpr s::uint32_t BOUND_SIZE = 0;
constexpr s::uint32_t BOUND_LOWER = 1;
constexpr s::uint32_t BOUND_UPPER = 2;
constexpr s::uint32_t BOUND_ONE = 3;
constexpr s::uint32_t BOUND_EXTENT = 4;
// whether the elements lie one after the other, by the steps between them
constexpr s::uint32_t BOUND_CONTIGUOUS = 5;

// PRODUCE's fourth operand. Of MATMUL: the argument is the array whose
// transposed one is meant. Of a reduction: gfortran calls its library, which
// rounds less. Of TRANSFER: SIZE is given. Of LBOUND and UBOUND: the argument
// is an expression, whose subscripts start at 1.
constexpr s::uint32_t PRODUCE_TRANSPOSED_A = 1;
constexpr s::uint32_t PRODUCE_TRANSPOSED_B = 2;
constexpr s::uint32_t PRODUCE_FUSED = 1;
constexpr s::uint32_t PRODUCE_SIZED = 1;
constexpr s::uint32_t PRODUCE_EXPRESSION = 1;

// The errors an I/O statement handles: IOSTAT= takes every one, ERR= not the
// end of a file or record, END= only that of a file.
constexpr s::uint32_t HANDLE_ALL = 1;
constexpr s::uint32_t HANDLE_ERRORS = 2;
constexpr s::uint32_t HANDLE_END = 4;

// What a dummy argument, or an automatic object, stands for while its unit is
// active; the form of an actual argument on the value stack. A procedure's
// address is that of its VM::Unit and its extent 0.
struct Ref {
  Slot address;
  s::uint32_t extent;   // bytes from address to the end of the variable or
                        // array it lies in: none beyond is ever touched
  s::uint32_t length;   // CHARACTER: of a value; else extent
};
static_assert(sizeof(Ref) == 2 * sizeof(Slot));

constexpr s::uint32_t NO_REF = UINT32_MAX;
// Ref::length of what is no text: a procedure that is no CHARACTER function,
// a dummy without an actual argument
constexpr s::uint32_t NO_LENGTH = UINT32_MAX;

struct ArrayDim {
  // the number of subscripts that the bounds declare
  s::uint64_t declared() const {
    return upper < lower ? 0
        : static_cast<s::uint64_t>(upper) - static_cast<s::uint64_t>(lower) + 1;
  }

  s::int64_t lower;
  s::int64_t upper;
  s::uint64_t extent;   // subscripts from lower on that are valid
  s::uint64_t stride;   // bytes between elements along this dimension
};

// An array of a unit, column-major from the byte offset base, or what ref
// stands for. Extents and strides of a dummy or automatic array, and bounds
// that are not constant, are known on entry to the unit.
struct ArrayDesc {
  // whether the dimension i has constant bounds
  bool is_fixed(s::size_t i) const {
    return (adjustable >> i & 1) == 0 and not (open and i + 1 == dims.size());
  }

  s::string name;
  s::vector<ArrayDim> dims;
  s::uint64_t count;    // elements
  FunType type;         // of an element; varlen: the length is the ref's
  s::uint32_t base;
  s::uint32_t extent;   // bytes from base to the end of the array, or of its
                        // COMMON block: what a procedure may reach
  s::uint32_t ref;      // or NO_REF
  s::uint32_t adjustable;   // bit i: the bounds of dims[i] are not constant
  bool automatic;
  bool assumed;         // A(*), or the A(1) of a dummy: as large as the
                        // actual argument (ADR-048)
  bool open;            // A(*) only: it has no last upper bound
  // the values of an array expression, a function or an array constructor:
  // ELEMENTS, PRODUCE or BUILD gives it its shape and memory until the
  // statement ends
  bool temporary = false;
  // a section of another array: SECTION or SECTION_LIST gives it its shape and
  // place, which the bounds here have as far as they are constant (ADR-061)
  bool section = false;
  // a PARAMETER: its elements, which are in no storage (ADR-064), else nullptr
  s::shared_ptr<const ConstantArray> constant{};
};

constexpr s::uint32_t NO_ARRAY = UINT32_MAX;

// "'A'", or what a temporary array has the values of, or a section
s::string array_text(const ArrayDesc& array);
// the same with "the array " before a name
s::string array_title(const ArrayDesc& array);
// The messages for a subscript of dimension dim, from 0, whose bounds are
// those of d, and for the step of a section there.
s::string outside_bounds(
    const ArrayDesc& array,
    s::size_t dim,
    const ArrayDim& d,
    s::int64_t index);
s::string zero_stride(const ArrayDesc& array, s::size_t dim);
// The message for items of an array constructor with m and n characters.
s::string different_lengths(s::uint64_t m, s::uint64_t n);
// The message for two arrays in one expression with m and n elements in
// dimension dim, from 0.
s::string different_shapes(
    const ArrayDesc& a,
    const ArrayDesc& b,
    s::size_t dim,
    s::uint64_t m,
    s::uint64_t n);

// The hidden cells of a loop over the elements of arrays: how many are left
// after this one, then for each array a cursor, its element's address and
// the bytes to the next one. The first cursor is of the array that gets the
// values, if there is one.
struct ElementCells {
  static constexpr s::uint32_t STEP = 8;
  static constexpr s::uint32_t CURSOR = 16;

  static s::uint32_t cursor(s::uint32_t cells, s::size_t i) {
    return cells + 8 + CURSOR * static_cast<s::uint32_t>(i);
  }
};

// A program unit, or an ENTRY of one: these follow it, and what is said of the
// body is there only. The main program is the first.
struct UnitDesc {
  s::string name;
  FunType result;       // VOID for a subroutine
  s::uint32_t entry;    // offset of its first instruction
  s::uint32_t refs;     // its first ref; one for a CHARACTER function's
                        // result, then the dummy arguments
  s::uint32_t params;   // number of these
  s::uint32_t cell;     // storage of another function's result
  s::uint32_t owner;    // the unit of an ENTRY, else itself
  s::uint32_t dummies;  // the refs the body uses: refs, or in a unit with
                        // ENTRYs those that the arguments are copied to
  s::uint32_t results;  // of them, first, those of CHARACTER results
  s::uint32_t dummy_count;  // all of them, 0 without ENTRYs
  s::uint32_t arrays;   // the body's in Chunk::arrays
  s::uint32_t array_count;
};

// A statement function.
struct FunctionDesc {
  s::string name;
  s::uint32_t entry;
};

// The storage of a scalar, an array or a COMMON block (/NAME/, of type
// UNKNOWN): its name in the disassembly; CHARACTER storage starts as blanks,
// all other as zero bytes.
struct Variable {
  s::string name;
  s::uint64_t size;     // bytes
  FunType type;
  s::uint32_t offset;
};

// Values that storage has when the program starts (DATA), over the zeros and
// blanks: count copies of size bytes, the first at offset, each stride bytes
// after the one before. They are values of element bytes each. Later ones
// overwrite earlier ones.
struct InitialData {
  s::uint32_t offset;
  s::uint32_t data;     // index into Chunk::data
  s::uint32_t size;
  s::uint32_t count;
  s::uint32_t stride;
  s::uint32_t element;
  TY type;
};

// Where an assigned GO TO goes for a label. Statement bodies are numbered
// intervals: the entry holds for a GO TO whose position is within
// [enter, exit). A label that ends several DO loops has an entry for each.
struct LabelTarget {
  // the order of Chunk::labels
  static bool before(const LabelTarget& a, const LabelTarget& b) {
    return a.label != b.label ? a.label < b.label : a.enter < b.enter;
  }

  int label;
  s::uint32_t target;
  s::uint32_t enter;
  s::uint32_t exit;
};

// The FORMAT statement an ASSIGNed label stands for.
struct FormatLabel {
  int label;
  s::uint32_t unit;     // index into Chunk::units
  s::uint32_t format;   // index into Chunk::formats
};

// A COMMON block that became larger than its place: what was at from goes to
// to, where the other bytes are zero.
struct StorageMove {
  s::uint32_t from;
  s::uint32_t to;
  s::uint32_t size;
};

// Takes the items from size on away.
template <typename T>
void cut_to(s::vector<T>& items, s::size_t size) {
  items.erase(items.begin() + static_cast<s::ptrdiff_t>(size), items.end());
}

// The compiled program: the boundary between compiler and VM. Holds no
// references into the source or the AST.
struct Chunk {
  // code from offset start on, up to the next run's, is of one line
  struct LineRun {
    s::uint32_t start;
    int line;           // 1-based physical line, see SourceMap
  };

  // How much there is: what a session has added since is after it, but for
  // the entries of labels.
  struct Extent {
    s::size_t code = 0;
    s::size_t constants = 0;
    s::size_t text = 0;
    s::size_t arrays = 0;
    s::size_t variables = 0;
    s::size_t initials = 0;
    s::size_t data = 0;
    s::size_t names = 0;
    s::size_t units = 0;
    s::size_t functions = 0;
    s::size_t refs = 0;
    s::size_t labels = 0;
    s::size_t label_lists = 0;
    s::size_t formats = 0;
    s::size_t format_labels = 0;
    s::size_t lines = 0;
    s::uint64_t storage_size = 0;
    s::size_t stack_size = 0;
    s::uint32_t format_sites = 0;
  };

  // the GO TO has no list of labels
  static constexpr s::uint32_t NO_LIST = UINT32_MAX;

  int line_at(s::size_t offset) const {
    auto after = s::upper_bound(
        lines.begin(), lines.end(), offset,
        [](s::size_t at, const LineRun& run) { return at < run.start; });
    return after == lines.begin() ? 0 : (after - 1)->line;
  }
  // words of the instruction at offset
  s::size_t instruction_size(s::size_t offset) const {
    int operands = op_info(static_cast<Op>(code[offset])).operands;
    return operands == VARIES ? 2 + s::size_t{code[offset + 1]}
                              : 1 + static_cast<s::size_t>(operands);
  }
  Extent extent() const;
  // removes what was added since
  void cut(const Extent& to);

  // an opcode is one word, so is each of its operands
  s::vector<s::uint32_t> code;
  s::vector<Slot> constants;
  s::string text;                  // characters of CHARACTER constants
  s::vector<ArrayDesc> arrays;
  s::vector<Variable> variables;   // by increasing offset
  s::vector<InitialData> initials;
  s::string data;                  // their bytes
  s::vector<s::string> names;      // of substring targets, for messages
  s::vector<UnitDesc> units;       // those the main program may reach
  s::vector<FunctionDesc> functions;
  s::vector<s::string> refs;       // names, for messages
  s::vector<LabelTarget> labels;   // assigned ones, by label, then enter
  s::vector<s::vector<int>> label_lists;     // of assigned GO TOs, sorted
  s::vector<FormatCode> formats;   // known when the program is compiled
  s::vector<FormatLabel> format_labels;
  s::vector<LineRun> lines;        // by increasing start
  s::vector<StorageMove> moves;    // in a session, in order
  s::uint64_t storage_size = 0;    // bytes of static storage
  // most slots in use: the sum over all units, none of which is active twice
  s::size_t stack_size = 0;
  s::uint32_t format_sites = 0;    // statements with a format in a variable
  // counts the changes of units and arrays that were there before
  s::uint32_t revision = 0;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_CHUNK_H
