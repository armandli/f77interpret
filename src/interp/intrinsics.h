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
#include <native_env.h>

namespace f77i {

// The intrinsic functions as the interpreter tells them apart: one for all
// names that do the same (SIN: DSIN, CSIN, CDSIN, ZSIN). ETIME, a macro of
// errno.h, is ELAPSED here; DIMENSION checks that DIM is 1, DIFFERENCE is DIM
// in constants. A native whose INTEGER result can wrap around needs a case in
// exceeded_size (exact.h), as test/exact_test.cpp checks. The last ones are
// no plain functions of values: first those that use files, processes, the
// clock or other state of the running program (ADR-058), also as a subroutine,
// then those of which the compiler makes other code.
#define F77I_FUNCTIONS                                                        \
  F77I_FUNCTION(ABS) F77I_FUNCTION(ACOS) F77I_FUNCTION(ACOSD)                 \
  F77I_FUNCTION(ACOSH) F77I_FUNCTION(ACOSPI) F77I_FUNCTION(ADJUSTL)           \
  F77I_FUNCTION(ADJUSTR) F77I_FUNCTION(AIMAG) F77I_FUNCTION(AINT)             \
  F77I_FUNCTION(ALL) F77I_FUNCTION(ANINT) F77I_FUNCTION(ANY)                  \
  F77I_FUNCTION(ASIN) F77I_FUNCTION(ASIND) F77I_FUNCTION(ASINH)               \
  F77I_FUNCTION(ASINPI) F77I_FUNCTION(ATAN) F77I_FUNCTION(ATAN2)              \
  F77I_FUNCTION(ATAN2D) F77I_FUNCTION(ATAN2PI) F77I_FUNCTION(ATAND)           \
  F77I_FUNCTION(ATANH) F77I_FUNCTION(ATANPI) F77I_FUNCTION(BESSEL_J0)         \
  F77I_FUNCTION(BESSEL_J1) F77I_FUNCTION(BESSEL_JN) F77I_FUNCTION(BESSEL_Y0)  \
  F77I_FUNCTION(BESSEL_Y1) F77I_FUNCTION(BESSEL_YN) F77I_FUNCTION(BGE)        \
  F77I_FUNCTION(BGT) F77I_FUNCTION(BLE) F77I_FUNCTION(BLT)                    \
  F77I_FUNCTION(BTEST) F77I_FUNCTION(CEILING) F77I_FUNCTION(CHAR)             \
  F77I_FUNCTION(COMPLEX) F77I_FUNCTION(CONJG) F77I_FUNCTION(COS)              \
  F77I_FUNCTION(COSD) F77I_FUNCTION(COSH) F77I_FUNCTION(COSPI)                \
  F77I_FUNCTION(COTAN) F77I_FUNCTION(COTAND) F77I_FUNCTION(COUNT)             \
  F77I_FUNCTION(CPU_TIME) F77I_FUNCTION(DIFFERENCE) F77I_FUNCTION(DIM)        \
  F77I_FUNCTION(DIMENSION)                                                    \
  F77I_FUNCTION(DOT_PRODUCT) F77I_FUNCTION(DPROD) F77I_FUNCTION(DSHIFTL)      \
  F77I_FUNCTION(DSHIFTR) F77I_FUNCTION(DTIME) F77I_FUNCTION(ELAPSED)          \
  F77I_FUNCTION(ERF) F77I_FUNCTION(ERFC) F77I_FUNCTION(ERFC_SCALED)           \
  F77I_FUNCTION(EXP) F77I_FUNCTION(EXPONENT) F77I_FUNCTION(FINDLOC)           \
  F77I_FUNCTION(FLOOR) F77I_FUNCTION(FRACTION) F77I_FUNCTION(GAMMA)           \
  F77I_FUNCTION(HYPOT) F77I_FUNCTION(IALL) F77I_FUNCTION(IAND)                \
  F77I_FUNCTION(IANY) F77I_FUNCTION(IBCLR) F77I_FUNCTION(IBITS)               \
  F77I_FUNCTION(IBSET) F77I_FUNCTION(ICHAR) F77I_FUNCTION(IEOR)               \
  F77I_FUNCTION(INDEX) F77I_FUNCTION(IOR) F77I_FUNCTION(IPARITY)              \
  F77I_FUNCTION(IRAND) F77I_FUNCTION(ISHFT) F77I_FUNCTION(ISHFTC)             \
  F77I_FUNCTION(ISNAN) F77I_FUNCTION(IS_IOSTAT_END)                           \
  F77I_FUNCTION(IS_IOSTAT_EOR) F77I_FUNCTION(LEADZ) F77I_FUNCTION(LEN)        \
  F77I_FUNCTION(LEN_TRIM) F77I_FUNCTION(LGE) F77I_FUNCTION(LGT)               \
  F77I_FUNCTION(LLE) F77I_FUNCTION(LLT) F77I_FUNCTION(LOC) F77I_FUNCTION(LOG) \
  F77I_FUNCTION(LOG10) F77I_FUNCTION(LOG_GAMMA) F77I_FUNCTION(MASKL)          \
  F77I_FUNCTION(MASKR) F77I_FUNCTION(MAX) F77I_FUNCTION(MAXLOC)               \
  F77I_FUNCTION(MAXVAL) F77I_FUNCTION(MCLOCK) F77I_FUNCTION(MERGE)            \
  F77I_FUNCTION(MERGE_BITS) F77I_FUNCTION(MIN) F77I_FUNCTION(MINLOC)          \
  F77I_FUNCTION(MINVAL) F77I_FUNCTION(MOD) F77I_FUNCTION(MODULO)              \
  F77I_FUNCTION(MVBITS) F77I_FUNCTION(NEAREST) F77I_FUNCTION(NEW_LINE)        \
  F77I_FUNCTION(NINT) F77I_FUNCTION(NORM2) F77I_FUNCTION(NOT)                 \
  F77I_FUNCTION(OUT_OF_RANGE) F77I_FUNCTION(PARITY) F77I_FUNCTION(POPCNT)     \
  F77I_FUNCTION(POPPAR) F77I_FUNCTION(PRODUCT) F77I_FUNCTION(RAND)            \
  F77I_FUNCTION(REPEAT) F77I_FUNCTION(ROTATE) F77I_FUNCTION(RRSPACING)        \
  F77I_FUNCTION(RSHIFT) F77I_FUNCTION(SCALE) F77I_FUNCTION(SCAN)              \
  F77I_FUNCTION(SELECTED_CHAR_KIND) F77I_FUNCTION(SELECTED_INT_KIND)          \
  F77I_FUNCTION(SELECTED_LOGICAL_KIND) F77I_FUNCTION(SELECTED_REAL_KIND)      \
  F77I_FUNCTION(SET_EXPONENT) F77I_FUNCTION(SHIFTL) F77I_FUNCTION(SHIFTR)     \
  F77I_FUNCTION(SIGN) F77I_FUNCTION(SIN) F77I_FUNCTION(SIND)                  \
  F77I_FUNCTION(SINH) F77I_FUNCTION(SINPI) F77I_FUNCTION(SPACING)             \
  F77I_FUNCTION(SQRT) F77I_FUNCTION(SRAND) F77I_FUNCTION(SUM)                 \
  F77I_FUNCTION(SYSTEM_CLOCK) F77I_FUNCTION(TAN) F77I_FUNCTION(TAND)          \
  F77I_FUNCTION(TANH) F77I_FUNCTION(TANPI) F77I_FUNCTION(TIME)                \
  F77I_FUNCTION(TRAILZ) F77I_FUNCTION(TRIM) F77I_FUNCTION(VERIFY)             \
  /* state of the program */                                                  \
  F77I_FUNCTION(ACCESS) F77I_FUNCTION(ALARM) F77I_FUNCTION(ARGUMENT_COUNT)    \
  F77I_FUNCTION(BACKTRACE) F77I_FUNCTION(CHDIR) F77I_FUNCTION(CHMOD)          \
  F77I_FUNCTION(CTIME) F77I_FUNCTION(DATE_AND_TIME)                           \
  F77I_FUNCTION(EXECUTE_COMMAND_LINE) F77I_FUNCTION(FDATE)                    \
  F77I_FUNCTION(FGET) F77I_FUNCTION(FGETC) F77I_FUNCTION(FNUM)                \
  F77I_FUNCTION(FPUT) F77I_FUNCTION(FPUTC) F77I_FUNCTION(FREE)                \
  F77I_FUNCTION(FSEEK) F77I_FUNCTION(FSTAT) F77I_FUNCTION(FTELL)              \
  F77I_FUNCTION(GERROR) F77I_FUNCTION(GETARG) F77I_FUNCTION(GETCWD)           \
  F77I_FUNCTION(GETENV) F77I_FUNCTION(GETGID) F77I_FUNCTION(GETLOG)           \
  F77I_FUNCTION(GETPID) F77I_FUNCTION(GETUID) F77I_FUNCTION(GET_COMMAND)      \
  F77I_FUNCTION(GET_COMMAND_ARGUMENT) F77I_FUNCTION(GET_ENVIRONMENT_VARIABLE) \
  F77I_FUNCTION(GMTIME) F77I_FUNCTION(HOSTNM) F77I_FUNCTION(IDATE)            \
  F77I_FUNCTION(IERRNO) F77I_FUNCTION(ISATTY) F77I_FUNCTION(ITIME)            \
  F77I_FUNCTION(KILL) F77I_FUNCTION(LINK) F77I_FUNCTION(LSTAT)                \
  F77I_FUNCTION(LTIME) F77I_FUNCTION(MALLOC) F77I_FUNCTION(PERROR)            \
  F77I_FUNCTION(RANDOM_INIT) F77I_FUNCTION(RANDOM_NUMBER)                     \
  F77I_FUNCTION(RANDOM_SEED) F77I_FUNCTION(RENAME) F77I_FUNCTION(SECNDS)      \
  F77I_FUNCTION(SIGNAL) F77I_FUNCTION(SLEEP) F77I_FUNCTION(SPLIT)             \
  F77I_FUNCTION(STAT) F77I_FUNCTION(SYMLNK) F77I_FUNCTION(SYSTEM)             \
  F77I_FUNCTION(TTYNAM) F77I_FUNCTION(UMASK) F77I_FUNCTION(UNLINK)            \
  /* a conversion, a constant, or about a whole array */                      \
  F77I_FUNCTION(CONVERT) F77I_FUNCTION(INQUIRY) F77I_FUNCTION(IS_CONTIGUOUS)  \
  F77I_FUNCTION(SIZEOF) F77I_FUNCTION(SIZE) F77I_FUNCTION(LBOUND)             \
  F77I_FUNCTION(UBOUND)                                                       \
  /* the value is an array */                                                 \
  F77I_FUNCTION(CSHIFT) F77I_FUNCTION(EOSHIFT) F77I_FUNCTION(MATMUL)          \
  F77I_FUNCTION(PACK) F77I_FUNCTION(RESHAPE) F77I_FUNCTION(SHAPE)             \
  F77I_FUNCTION(SPREAD) F77I_FUNCTION(TRANSPOSE) F77I_FUNCTION(UNPACK)        \
  F77I_FUNCTION(TRANSFER)

enum class IF : s::uint8_t {
#define F77I_FUNCTION(name) name,
  F77I_FUNCTIONS
#undef F77I_FUNCTION
};

// Whether f uses the state of the program: its natives take the variables of
// a reference or CALL as Targets.
constexpr bool uses_state(IF f) {
  return f >= IF::ACCESS and f <= IF::UNLINK;
}

// Whether the value of f is one for a whole array, or, with DIM, for each line
// of it along that dimension: a number, or a position.
constexpr bool is_location(IF f) {
  return f == IF::MAXLOC or f == IF::MINLOC or f == IF::FINDLOC;
}
constexpr bool is_reduction(IF f) {
  switch (f) {
  case IF::ALL: case IF::ANY: case IF::COUNT: case IF::IALL: case IF::IANY:
  case IF::IPARITY: case IF::MAXVAL: case IF::MINVAL: case IF::NORM2:
  case IF::PARITY: case IF::PRODUCT: case IF::SUM:
    return true;

  default:
    return is_location(f);
  }
}
// Whether the value of a reference to f is an array, or that of some is.
constexpr bool may_be_array(IF f) {
  return is_reduction(f) or f == IF::LBOUND or f == IF::UBOUND or
         f >= IF::CSHIFT;
}

// The slots that PRODUCE pops for f; its other arguments are arrays.
constexpr s::size_t product_slots(IF f) {
  switch (f) {
  // a scalar SOURCE, as a Ref; DIM and NCOPIES
  case IF::SPREAD:
  // SHIFT, a scalar BOUNDARY, as a Ref; DIM
  case IF::EOSHIFT:
  // the bytes of MOLD, a scalar SOURCE, as a Ref; SIZE
  case IF::TRANSFER:
    return 4;

  // SHIFT and DIM; a scalar FIELD, as a Ref
  case IF::CSHIFT: case IF::UNPACK:
    return 2;

  // a scalar MASK
  case IF::PACK:
    return 1;

  // DIM, or 0; a scalar MASK; BACK
  case IF::MAXLOC: case IF::MINLOC: case IF::FINDLOC:
    return 3;

  default:
    return is_reduction(f) ? 2 : 0;
  }
}

s::string_view function_name(IF f);

// The function an intrinsic's name, a key, stands for (DSIN: SIN); nullopt
// for one that is not supported.
s::optional<IF> intrinsic_function(s::string_view name);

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
