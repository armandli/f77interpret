#ifndef F77INTERPRET_INTERP_INTRINSICS_H
#define F77INTERPRET_INTERP_INTRINSICS_H

#include <cstddef>
#include <cstdint>

#include <optional>
#include <span>
#include <string>
#include <string_view>

#include <alias.h>
#include <chunk.h>
#include <fun_type.h>

namespace f77i {

// The intrinsic functions as the interpreter tells them apart: one for all
// names that do the same (SIN: DSIN, CSIN, CDSIN, ZSIN). ETIME, a macro of
// errno.h, is ELAPSED here. Those of the last lines have no native: the
// compiler makes other code of them.
#define F77I_FUNCTIONS                                                        \
  F77I_FUNCTION(ABS) F77I_FUNCTION(ACOS) F77I_FUNCTION(ACOSD)                 \
  F77I_FUNCTION(ACOSH) F77I_FUNCTION(ADJUSTL) F77I_FUNCTION(ADJUSTR)          \
  F77I_FUNCTION(AIMAG) F77I_FUNCTION(AINT) F77I_FUNCTION(ALL)                 \
  F77I_FUNCTION(ANINT) F77I_FUNCTION(ANY) F77I_FUNCTION(ASIN)                 \
  F77I_FUNCTION(ASIND) F77I_FUNCTION(ASINH) F77I_FUNCTION(ATAN)               \
  F77I_FUNCTION(ATAN2) F77I_FUNCTION(ATAN2D) F77I_FUNCTION(ATAND)             \
  F77I_FUNCTION(ATANH) F77I_FUNCTION(BESSEL_J0) F77I_FUNCTION(BESSEL_J1)      \
  F77I_FUNCTION(BESSEL_JN) F77I_FUNCTION(BESSEL_Y0)                           \
  F77I_FUNCTION(BESSEL_Y1) F77I_FUNCTION(BESSEL_YN) F77I_FUNCTION(BGE)        \
  F77I_FUNCTION(BGT) F77I_FUNCTION(BLE) F77I_FUNCTION(BLT)                    \
  F77I_FUNCTION(BTEST) F77I_FUNCTION(CEILING) F77I_FUNCTION(CHAR)             \
  F77I_FUNCTION(COMPLEX) F77I_FUNCTION(CONJG) F77I_FUNCTION(COS)              \
  F77I_FUNCTION(COSD) F77I_FUNCTION(COSH) F77I_FUNCTION(COTAN)                \
  F77I_FUNCTION(COTAND) F77I_FUNCTION(COUNT) F77I_FUNCTION(CPU_TIME)          \
  F77I_FUNCTION(DIM) F77I_FUNCTION(DOT_PRODUCT) F77I_FUNCTION(DPROD)          \
  F77I_FUNCTION(DSHIFTL) F77I_FUNCTION(DSHIFTR) F77I_FUNCTION(DTIME)          \
  F77I_FUNCTION(ELAPSED) F77I_FUNCTION(ERF) F77I_FUNCTION(ERFC)               \
  F77I_FUNCTION(EXP) F77I_FUNCTION(EXPONENT) F77I_FUNCTION(FLOOR)             \
  F77I_FUNCTION(FRACTION) F77I_FUNCTION(GAMMA) F77I_FUNCTION(HYPOT)           \
  F77I_FUNCTION(IAND) F77I_FUNCTION(IBCLR) F77I_FUNCTION(IBITS)               \
  F77I_FUNCTION(IBSET) F77I_FUNCTION(ICHAR) F77I_FUNCTION(IEOR)               \
  F77I_FUNCTION(INDEX) F77I_FUNCTION(IOR) F77I_FUNCTION(IRAND)                \
  F77I_FUNCTION(ISHFT) F77I_FUNCTION(ISHFTC) F77I_FUNCTION(ISNAN)             \
  F77I_FUNCTION(IS_IOSTAT_END) F77I_FUNCTION(IS_IOSTAT_EOR)                   \
  F77I_FUNCTION(LEADZ) F77I_FUNCTION(LEN) F77I_FUNCTION(LEN_TRIM)             \
  F77I_FUNCTION(LGE) F77I_FUNCTION(LGT) F77I_FUNCTION(LLE)                    \
  F77I_FUNCTION(LLT) F77I_FUNCTION(LOC) F77I_FUNCTION(LOG)                    \
  F77I_FUNCTION(LOG10) F77I_FUNCTION(LOG_GAMMA) F77I_FUNCTION(MASKL)          \
  F77I_FUNCTION(MASKR) F77I_FUNCTION(MAX) F77I_FUNCTION(MAXVAL)               \
  F77I_FUNCTION(MCLOCK) F77I_FUNCTION(MERGE) F77I_FUNCTION(MERGE_BITS)        \
  F77I_FUNCTION(MIN) F77I_FUNCTION(MINVAL) F77I_FUNCTION(MOD)                 \
  F77I_FUNCTION(MODULO) F77I_FUNCTION(MVBITS) F77I_FUNCTION(NEAREST)          \
  F77I_FUNCTION(NEW_LINE) F77I_FUNCTION(NINT) F77I_FUNCTION(NOT)              \
  F77I_FUNCTION(POPCNT) F77I_FUNCTION(POPPAR) F77I_FUNCTION(PRODUCT)          \
  F77I_FUNCTION(RAND) F77I_FUNCTION(REPEAT) F77I_FUNCTION(ROTATE)             \
  F77I_FUNCTION(RRSPACING)                                                    \
  F77I_FUNCTION(RSHIFT) F77I_FUNCTION(SCALE) F77I_FUNCTION(SCAN)              \
  F77I_FUNCTION(SELECTED_INT_KIND)                                            \
  F77I_FUNCTION(SELECTED_REAL_KIND) F77I_FUNCTION(SET_EXPONENT)               \
  F77I_FUNCTION(SHIFTL) F77I_FUNCTION(SHIFTR) F77I_FUNCTION(SIGN)             \
  F77I_FUNCTION(SIN) F77I_FUNCTION(SIND) F77I_FUNCTION(SINH)                  \
  F77I_FUNCTION(SPACING) F77I_FUNCTION(SQRT) F77I_FUNCTION(SRAND)             \
  F77I_FUNCTION(SUM) F77I_FUNCTION(SYSTEM_CLOCK) F77I_FUNCTION(TAN)           \
  F77I_FUNCTION(TAND) F77I_FUNCTION(TANH) F77I_FUNCTION(TIME)                 \
  F77I_FUNCTION(TRAILZ) F77I_FUNCTION(TRIM) F77I_FUNCTION(VERIFY)             \
  /* a conversion, a constant, or about a whole array */                      \
  F77I_FUNCTION(CONVERT) F77I_FUNCTION(ZERO) F77I_FUNCTION(INQUIRY)           \
  F77I_FUNCTION(SIZEOF) F77I_FUNCTION(SIZE) F77I_FUNCTION(LBOUND)             \
  F77I_FUNCTION(UBOUND)                                                       \
  F77I_FUNCTION(TRANSFER)

enum class IF : s::uint8_t {
#define F77I_FUNCTION(name) name,
  F77I_FUNCTIONS
#undef F77I_FUNCTION
};

// The function an intrinsic's name, a key, stands for (DSIN: SIN); nullopt
// for one that is not supported.
s::optional<IF> intrinsic_function(s::string_view name);

// What natives need of the one who calls them: the VM, or the compiler for
// constant arguments.
struct NativeEnv {
  static constexpr s::uint64_t RANDOM_START = 123459876;    // of a flag 1

  NativeEnv() = default;
  NativeEnv(const NativeEnv&) = delete;
  NativeEnv& operator=(const NativeEnv&) = delete;
  virtual ~NativeEnv() = default;

  // memory for a character value, until the statement ends
  virtual char* native_text(s::size_t size) = 0;
  // ends the program: the arguments are not valid
  [[noreturn]] virtual void native_error(s::string_view message) = 0;

  s::uint64_t random = 1;             // of RAND, IRAND and SRAND
  double last_time[2] = {0, 0};       // user and system time, of DTIME
};

// A function for arguments of one type (ADR-050). call finds the arguments
// at at, in slots as the value stack has them, and leaves the result there.
struct Native {
  void (*call)(NativeEnv& env, Slot* at);
  FunType type;           // of the first argument; size 0: any
  FunType result;         // size 0: that of the arguments
  Op op;                  // does the same without the call; else NATIVE
  s::uint8_t pops;        // slots
  s::uint8_t pushes;
  IF function;
};
// The operand of the instruction NATIVE is an index into them.
s::span<const Native> natives();

// The native of f for a first argument of type type with a result of type
// result, or, when none has that, the first for type.
s::optional<s::uint32_t> find_native(IF f, FunType type, FunType result);

// "SIN REAL"
s::string native_name(const Native& native);

} // namespace f77i

#endif // F77INTERPRET_INTERP_INTRINSICS_H
