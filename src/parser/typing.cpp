#include <typing.h>

#include <algorithm>
#include <array>
#include <limits>
#include <string>
#include <string_view>

#include <parser_util.h>
#include <symbol_table.h>

namespace f77i {

namespace {

constexpr s::uint8_t bit(TY type) {
  return static_cast<s::uint8_t>(1u << static_cast<unsigned>(type));
}

constexpr s::uint8_t INT_REAL =
    bit(TY::INTEGER) | bit(TY::REAL) | bit(TY::DOUBLE);
constexpr s::uint8_t FLOAT = bit(TY::REAL) | bit(TY::DOUBLE) | bit(TY::COMPLEX);
constexpr s::uint8_t REAL_ONLY = bit(TY::REAL) | bit(TY::DOUBLE);
constexpr s::uint8_t NUMERIC = INT_REAL | bit(TY::COMPLEX);
constexpr s::uint8_t CPLX = bit(TY::COMPLEX);
constexpr s::uint8_t INT = bit(TY::INTEGER);
constexpr s::uint8_t CHR = bit(TY::CHARACTER);
constexpr s::uint8_t LOG = bit(TY::LOGICAL);
// any known type
constexpr s::uint8_t ANY = NUMERIC | CHR | LOG;

constexpr FunType I1(TY::INTEGER, 1);
constexpr FunType I2(TY::INTEGER, 2);
constexpr FunType I4(TY::INTEGER);
constexpr FunType I8(TY::INTEGER, 8);
constexpr FunType R4(TY::REAL);
constexpr FunType R8(TY::DOUBLE);
constexpr FunType C8(TY::COMPLEX);
constexpr FunType C16(TY::COMPLEX, 16);
constexpr FunType L4(TY::LOGICAL);
constexpr FunType CH(TY::CHARACTER);
constexpr FunType STR(TY::CHARACTER, VT::VARLEN);

bool is_real(TY type) { return type == TY::REAL or type == TY::DOUBLE; }

// INTEGER, REAL and DOUBLE (one gfortran type, two kinds), COMPLEX
int type_class(TY type) {
  return is_real(type) ? static_cast<int>(TY::REAL) : static_cast<int>(type);
}

constexpr IntrinsicInfo intrinsic(
    IR rule,
    FunType fixed,
    s::uint8_t domain,
    s::uint8_t min_args,
    s::uint8_t max_args,
    s::uint8_t kind_index)
{
  return IntrinsicInfo{
    .fixed = fixed,
    .rule = rule,
    .domain = domain,
    .domain2 = 0,
    .domain3 = 0,
    .min_args = min_args,
    .max_args = max_args,
    .kind_index = kind_index,
    .arg_size = 0,
    .checked = MANY_ARGS,
    .same_kind = 0,
    .bare_arg = BareArg::VALUE,
    .passable = true,
    .declarable = false,
    .array = false,
    .constant = true,
    .inquiry = false,
    .model = false,
  };
}

// A fixed result type; the arguments may have any kind of domain's types.
IntrinsicInfo fixed(
    FunType type,
    s::uint8_t domain,
    s::uint8_t min_args = 1,
    s::uint8_t max_args = 1,
    s::uint8_t kind_index = 0)
{
  return intrinsic(IR::FIXED, type, domain, min_args, max_args, kind_index);
}

IntrinsicInfo fixed(
    TY type,
    s::uint8_t domain,
    s::uint8_t min_args = 1,
    s::uint8_t max_args = 1,
    s::uint8_t kind_index = 0)
{
  return fixed(FunType(type), domain, min_args, max_args, kind_index);
}

// A specific name: every argument has type arg, kind included (gfortran:
// "type mismatch in argument 'a'; pass 'INTEGER(2)' to 'INTEGER(4)'").
IntrinsicInfo specific(
    FunType type,
    FunType arg,
    s::uint8_t min_args = 1,
    s::uint8_t max_args = 1)
{
  IntrinsicInfo info = fixed(type, bit(arg.type), min_args, max_args);
  info.arg_size = static_cast<s::uint8_t>(arg.size);
  return info;
}

IntrinsicInfo specific(
    TY type,
    FunType arg,
    s::uint8_t min_args = 1,
    s::uint8_t max_args = 1)
{
  return specific(FunType(type), arg, min_args, max_args);
}

IntrinsicInfo generic(
    IR rule,
    s::uint8_t domain,
    s::uint8_t min_args = 1,
    s::uint8_t max_args = 1,
    s::uint8_t kind_index = 0,
    bool same_kind = false)
{
  IntrinsicInfo info = intrinsic(rule, FunType(TY::UNKNOWN), domain, min_args,
                                 max_args, kind_index);
  info.same_kind = same_kind ? 2 : 0;
  return info;
}

// F77 intrinsics gfortran -std=legacy does not allow as actual arguments:
// INTRINSIC NAME then CALL S(NAME) was probed for every name of the table.
constexpr s::array<const char*, 30> NOT_PASSABLE = {
  "AMAX0", "AMAX1", "AMIN0", "AMIN1", "CHAR", "CMPLX", "DBLE", "DCMPLX",
  "DMAX1", "DMIN1", "DREAL", "FLOAT", "ICHAR", "IDINT", "IFIX", "INT", "LGE",
  "LGT", "LLE", "LLT", "LOG", "LOG10", "MAX", "MAX0", "MAX1", "MIN", "MIN0",
  "MIN1", "REAL", "SNGL",
};

// Argument counts as gfortran -std=legacy checks them: the F77 ones plus
// the KIND argument of INT, NINT, ICHAR, LEN, INDEX, REAL, AINT, ANINT,
// CHAR and CMPLX, the BACK argument of INDEX and ATAN(Y, X) (Fortran 90 and
// 2008); the specific names take none (IFIX(2.0, 8): Too many arguments).
// Argument types as gfortran checks them: MAX0, AMAX1, DMAX1 and the other
// MAX and MIN specifics take any kind of their type (MAX1(D, R)).
umap<s::string, IntrinsicInfo> f77_intrinsics() {
  constexpr s::uint8_t N = MANY_ARGS;
  auto index = [] {
    IntrinsicInfo info = fixed(TY::INTEGER, CHR, 2, 4, 3);
    info.checked = 2;  // BACK is LOGICAL
    return info;
  };
  return {
    {"INT", fixed(TY::INTEGER, NUMERIC, 1, 2, 1)},
    {"IFIX", specific(TY::INTEGER, R4)}, {"IDINT", specific(TY::INTEGER, R8)},
    {"NINT", fixed(TY::INTEGER, REAL_ONLY, 1, 2, 1)},
    {"IDNINT", specific(TY::INTEGER, R8)},
    {"ICHAR", fixed(TY::INTEGER, CHR, 1, 2, 1)},
    {"LEN", fixed(TY::INTEGER, CHR, 1, 2, 1)}, {"INDEX", index()},
    {"IABS", specific(TY::INTEGER, I4)},
    {"ISIGN", specific(TY::INTEGER, I4, 2, 2)},
    {"IDIM", specific(TY::INTEGER, I4, 2, 2)},
    {"MAX0", fixed(TY::INTEGER, INT, 2, N)},
    {"MIN0", fixed(TY::INTEGER, INT, 2, N)},
    {"MAX1", fixed(TY::INTEGER, REAL_ONLY, 2, N)},
    {"MIN1", fixed(TY::INTEGER, REAL_ONLY, 2, N)},
    {"FLOAT", fixed(TY::REAL, INT)}, {"SNGL", fixed(TY::REAL, REAL_ONLY)},
    {"AMAX0", fixed(TY::REAL, INT, 2, N)},
    {"AMIN0", fixed(TY::REAL, INT, 2, N)},
    {"AMAX1", fixed(TY::REAL, REAL_ONLY, 2, N)},
    {"AMIN1", fixed(TY::REAL, REAL_ONLY, 2, N)},
    {"ALOG", specific(TY::REAL, R4)}, {"ALOG10", specific(TY::REAL, R4)},
    {"AMOD", specific(TY::REAL, R4, 2, 2)}, {"CABS", specific(TY::REAL, C8)},
    {"DBLE", fixed(TY::DOUBLE, NUMERIC)},
    {"DPROD", specific(TY::DOUBLE, R4, 2, 2)},
    {"DABS", specific(TY::DOUBLE, R8)}, {"DSQRT", specific(TY::DOUBLE, R8)},
    {"DEXP", specific(TY::DOUBLE, R8)}, {"DLOG", specific(TY::DOUBLE, R8)},
    {"DLOG10", specific(TY::DOUBLE, R8)}, {"DSIN", specific(TY::DOUBLE, R8)},
    {"DCOS", specific(TY::DOUBLE, R8)}, {"DTAN", specific(TY::DOUBLE, R8)},
    {"DASIN", specific(TY::DOUBLE, R8)}, {"DACOS", specific(TY::DOUBLE, R8)},
    {"DATAN", specific(TY::DOUBLE, R8)},
    {"DATAN2", specific(TY::DOUBLE, R8, 2, 2)},
    {"DSINH", specific(TY::DOUBLE, R8)}, {"DCOSH", specific(TY::DOUBLE, R8)},
    {"DTANH", specific(TY::DOUBLE, R8)},
    {"DMOD", specific(TY::DOUBLE, R8, 2, 2)},
    {"DSIGN", specific(TY::DOUBLE, R8, 2, 2)},
    {"DDIM", specific(TY::DOUBLE, R8, 2, 2)},
    {"DINT", specific(TY::DOUBLE, R8)}, {"DNINT", specific(TY::DOUBLE, R8)},
    {"DMAX1", fixed(TY::DOUBLE, REAL_ONLY, 2, N)},
    {"DMIN1", fixed(TY::DOUBLE, REAL_ONLY, 2, N)},
    {"DIMAG", specific(TY::DOUBLE, C16)}, {"DREAL", specific(TY::DOUBLE, C16)},
    {"CMPLX", fixed(TY::COMPLEX, NUMERIC, 1, 3, 2)},
    {"CSQRT", specific(TY::COMPLEX, C8)}, {"CEXP", specific(TY::COMPLEX, C8)},
    {"CLOG", specific(TY::COMPLEX, C8)}, {"CSIN", specific(TY::COMPLEX, C8)},
    {"CCOS", specific(TY::COMPLEX, C8)},
    {"DCMPLX", fixed(C16, NUMERIC, 1, 2)}, {"DCONJG", specific(C16, C16)},
    {"CHAR", fixed(TY::CHARACTER, INT, 1, 2, 1)},
    {"LGE", fixed(TY::LOGICAL, CHR, 2, 2)},
    {"LGT", fixed(TY::LOGICAL, CHR, 2, 2)},
    {"LLE", fixed(TY::LOGICAL, CHR, 2, 2)},
    {"LLT", fixed(TY::LOGICAL, CHR, 2, 2)},
    {"ABS", generic(IR::ABS, NUMERIC)},
    {"MOD", generic(IR::SAME, INT_REAL, 2, 2)},
    {"SIGN", generic(IR::SAME, INT_REAL, 2, 2, 0, true)},
    {"DIM", generic(IR::SAME, INT_REAL, 2, 2)},
    {"MAX", generic(IR::SAME, INT_REAL | CHR, 2, N)},
    {"MIN", generic(IR::SAME, INT_REAL | CHR, 2, N)},
    {"AINT", generic(IR::SAME, REAL_ONLY, 1, 2, 1)},
    {"ANINT", generic(IR::SAME, REAL_ONLY, 1, 2, 1)},
    {"LOG10", generic(IR::SAME, REAL_ONLY)},
    {"ATAN2", generic(IR::SAME, REAL_ONLY, 2, 2, 0, true)},
    // gfortran accepts COMPLEX arguments for these (Fortran 2008)
    {"SQRT", generic(IR::SAME, FLOAT)}, {"EXP", generic(IR::SAME, FLOAT)},
    {"LOG", generic(IR::SAME, FLOAT)}, {"SIN", generic(IR::SAME, FLOAT)},
    {"COS", generic(IR::SAME, FLOAT)}, {"TAN", generic(IR::SAME, FLOAT)},
    {"ASIN", generic(IR::SAME, FLOAT)}, {"ACOS", generic(IR::SAME, FLOAT)},
    {"ATAN", generic(IR::SAME, FLOAT, 1, 2, 0, true)},
    {"SINH", generic(IR::SAME, FLOAT)}, {"COSH", generic(IR::SAME, FLOAT)},
    {"TANH", generic(IR::SAME, FLOAT)},
    {"CONJG", generic(IR::SAME, CPLX)},
    {"REAL", generic(IR::PART, NUMERIC, 1, 2, 1)},
    {"AIMAG", generic(IR::PART, CPLX)},
  };
}

const umap<s::string, IntrinsicInfo>& intrinsic_table() {
  static const umap<s::string, IntrinsicInfo> table = [] {
    umap<s::string, IntrinsicInfo> entries = f77_intrinsics();
    for (const char* name : NOT_PASSABLE)
      entries.at(name).passable = false;
    // gfortran accepts INT(F) and ABS(F) of an EXTERNAL F without a type
    for (const char* name : {"ABS", "INT"})
      entries.at(name).bare_arg = BareArg::EXTERNAL;
    for (const char* name : {"AMAX0", "AMAX1", "AMIN0", "AMIN1", "DMAX1",
                             "DMIN1", "FLOAT", "LGE", "LGT", "LLE", "LLT",
                             "MAX0", "MAX1", "MIN0", "MIN1", "SNGL"})
      entries.at(name).declarable = true;
    entries.at("LEN").inquiry = true;
    return entries;
  }();
  return table;
}

// How an extension intrinsic goes with procedure names: PASSABLE as an
// actual argument, or its own argument (BareArg).
enum class PA : int { NONE, PASSABLE, EXTERNAL, PROCEDURE };

constexpr IntrinsicInfo extension(
    IR rule,
    FunType fixed,
    s::uint8_t min_args,
    s::uint8_t max_args,
    s::uint8_t kind_index,
    PA procedure)
{
  IntrinsicInfo info =
      intrinsic(rule, fixed, ANY, min_args, max_args, kind_index);
  info.passable = procedure == PA::PASSABLE;
  if (procedure == PA::EXTERNAL) info.bare_arg = BareArg::EXTERNAL;
  if (procedure == PA::PROCEDURE) info.bare_arg = BareArg::PROCEDURE;
  return info;
}

constexpr IntrinsicInfo gnu(
    FunType type,
    s::uint8_t min_args,
    s::uint8_t max_args,
    s::uint8_t kind_index = 0,
    PA procedure = PA::NONE)
{
  return extension(
      IR::FIXED, type, min_args, max_args, kind_index, procedure);
}

constexpr IntrinsicInfo gnu(
    IR rule,
    s::uint8_t min_args,
    s::uint8_t max_args,
    s::uint8_t kind_index = 0,
    PA procedure = PA::NONE)
{
  return extension(rule, FunType(TY::UNKNOWN), min_args, max_args, kind_index,
                   procedure);
}

constexpr IntrinsicInfo declarable(
    FunType type,
    s::uint8_t min_args,
    s::uint8_t max_args)
{
  IntrinsicInfo info = gnu(type, min_args, max_args);
  info.declarable = true;
  return info;
}

constexpr IntrinsicInfo promote(
    FunType least,
    s::uint8_t min_args,
    s::uint8_t max_args)
{
  return extension(IR::PROMOTE, least, min_args, max_args, 0, PA::NONE);
}

struct NamedIntrinsic {
  s::string_view name;
  IntrinsicInfo info;
};

// Functions gfortran -std=legacy knows beyond the F77 table, sorted: each
// was probed with a valid call under IMPLICIT NONE (the candidates are the
// lowercase names in gfortran 16's f951; subroutines, coarray inquiries
// and functions needing pointers, allocatables or optional dummies are
// left out). Result types, argument counts, KIND positions and procedure
// arguments were probed too, with every combination of argument types that
// gfortran accepts. The type of an array result is its element type.
constexpr s::array<NamedIntrinsic, 233> GNU_RESULTS = {{
  {"ACCESS", gnu(I4, 2, 2)}, {"ACHAR", gnu(CH, 1, 2, 1)},
  {"ACOSD", gnu(IR::FIRST, 1, 1)},
  {"ACOSH", gnu(IR::FIRST, 1, 1, 0, PA::PASSABLE)},
  {"ACOSPI", gnu(IR::FIRST, 1, 1)}, {"ADJUSTL", gnu(IR::FIRST, 1, 1)},
  {"ADJUSTR", gnu(IR::FIRST, 1, 1)}, {"ALGAMA", gnu(IR::FIRST, 1, 1)},
  {"ALL", gnu(IR::FIRST, 1, 2)}, {"AND", gnu(IR::FIRST, 2, 2)},
  {"ANY", gnu(IR::FIRST, 1, 2)},
  {"ASIND", gnu(IR::FIRST, 1, 1)},
  {"ASINH", gnu(IR::FIRST, 1, 1, 0, PA::PASSABLE)},
  {"ASINPI", gnu(IR::FIRST, 1, 1)}, {"ATAN2D", gnu(IR::FIRST, 2, 2)},
  {"ATAN2PI", gnu(IR::FIRST, 2, 2)}, {"ATAND", gnu(IR::FIRST, 1, 2)},
  {"ATANH", gnu(IR::FIRST, 1, 1, 0, PA::PASSABLE)},
  {"ATANPI", gnu(IR::FIRST, 1, 2)}, {"BESJ0", gnu(IR::FIRST, 1, 1)},
  {"BESJ1", gnu(IR::FIRST, 1, 1)}, {"BESJN", gnu(IR::LAST, 2, 2)},
  {"BESSEL_J0", gnu(IR::FIRST, 1, 1)}, {"BESSEL_J1", gnu(IR::FIRST, 1, 1)},
  {"BESSEL_JN", gnu(IR::LAST, 2, 3)}, {"BESSEL_Y0", gnu(IR::FIRST, 1, 1)},
  {"BESSEL_Y1", gnu(IR::FIRST, 1, 1)}, {"BESSEL_YN", gnu(IR::LAST, 2, 3)},
  {"BESY0", gnu(IR::FIRST, 1, 1)}, {"BESY1", gnu(IR::FIRST, 1, 1)},
  {"BESYN", gnu(IR::LAST, 2, 2)}, {"BGE", declarable(L4, 2, 2)},
  {"BGT", declarable(L4, 2, 2)}, {"BIT_SIZE", gnu(IR::FIRST, 1, 1)},
  {"BLE", declarable(L4, 2, 2)}, {"BLT", declarable(L4, 2, 2)},
  {"BTEST", gnu(L4, 2, 2)}, {"CCOTAN", gnu(C8, 1, 1)},
  {"CDABS", gnu(R8, 1, 1, 0, PA::PASSABLE)},
  {"CDCOS", gnu(C16, 1, 1, 0, PA::PASSABLE)},
  {"CDEXP", gnu(C16, 1, 1, 0, PA::PASSABLE)},
  {"CDLOG", gnu(C16, 1, 1, 0, PA::PASSABLE)},
  {"CDSIN", gnu(C16, 1, 1, 0, PA::PASSABLE)},
  {"CDSQRT", gnu(C16, 1, 1, 0, PA::PASSABLE)}, {"CEILING", gnu(I4, 1, 2, 1)},
  {"CHDIR", gnu(I4, 1, 1)}, {"CHMOD", gnu(I4, 2, 2)},
  {"COMMAND_ARGUMENT_COUNT", gnu(I4, 0, 0)}, {"COMPLEX", promote(C8, 2, 2)},
  {"COSD", gnu(IR::FIRST, 1, 1)}, {"COSPI", gnu(IR::FIRST, 1, 1)},
  {"COTAN", gnu(IR::FIRST, 1, 1)}, {"COTAND", gnu(IR::FIRST, 1, 1)},
  {"COUNT", gnu(I4, 1, 3, 2)}, {"CSHIFT", gnu(IR::FIRST, 2, 3)},
  {"CTIME", gnu(STR, 1, 1)}, {"DACOSD", gnu(R8, 1, 1)},
  {"DACOSH", gnu(R8, 1, 1, 0, PA::PASSABLE)}, {"DASIND", gnu(R8, 1, 1)},
  {"DASINH", gnu(R8, 1, 1, 0, PA::PASSABLE)}, {"DATAN2D", gnu(R8, 2, 2)},
  {"DATAND", gnu(R8, 1, 1)}, {"DATANH", gnu(R8, 1, 1, 0, PA::PASSABLE)},
  {"DBESJ0", gnu(R8, 1, 1)}, {"DBESJ1", gnu(R8, 1, 1)},
  {"DBESJN", gnu(IR::LAST, 2, 2)}, {"DBESY0", gnu(R8, 1, 1)},
  {"DBESY1", gnu(R8, 1, 1)}, {"DBESYN", gnu(IR::LAST, 2, 2)},
  {"DCOSD", gnu(R8, 1, 1)}, {"DCOTAN", gnu(R8, 1, 1)},
  {"DCOTAND", gnu(R8, 1, 1)}, {"DERF", gnu(R8, 1, 1)}, {"DERFC", gnu(R8, 1, 1)},
  {"DFLOAT", gnu(R8, 1, 1)}, {"DGAMMA", gnu(R8, 1, 1)},
  {"DIGITS", gnu(I4, 1, 1)}, {"DLGAMA", gnu(R8, 1, 1)},
  {"DOT_PRODUCT", promote(I1, 2, 2)}, {"DSHIFTL", gnu(IR::FIRST, 3, 3)},
  {"DSHIFTR", gnu(IR::FIRST, 3, 3)}, {"DSIND", gnu(R8, 1, 1)},
  {"DTAND", gnu(R8, 1, 1)}, {"DTIME", declarable(R4, 1, 1)},
  {"EOSHIFT", gnu(IR::FIRST, 2, 4)}, {"EPSILON", gnu(IR::FIRST, 1, 1)},
  {"ERF", gnu(IR::FIRST, 1, 1)}, {"ERFC", gnu(IR::FIRST, 1, 1)},
  {"ERFC_SCALED", gnu(IR::FIRST, 1, 1)}, {"ETIME", declarable(R4, 1, 1)},
  {"EXPONENT", gnu(I4, 1, 1)}, {"FDATE", gnu(STR, 0, 0)},
  {"FGET", gnu(I4, 1, 1)}, {"FGETC", gnu(I4, 2, 2)},
  {"FINDLOC", gnu(I4, 2, 6, 4)}, {"FLOOR", gnu(I4, 1, 2, 1)},
  {"FNUM", gnu(I4, 1, 1)}, {"FPUT", gnu(I4, 1, 1)}, {"FPUTC", gnu(I4, 2, 2)},
  {"FRACTION", gnu(IR::FIRST, 1, 1)}, {"FSTAT", gnu(I4, 2, 2)},
  {"FTELL", gnu(I8, 1, 1)}, {"GAMMA", gnu(IR::FIRST, 1, 1)},
  {"GETCWD", gnu(I4, 1, 1)}, {"GETGID", gnu(I4, 0, 0)},
  {"GETPID", gnu(I4, 0, 0)}, {"GETUID", gnu(I4, 0, 0)},
  {"HOSTNM", gnu(I4, 1, 1)}, {"HUGE", gnu(IR::FIRST, 1, 1)},
  {"HYPOT", gnu(IR::FIRST, 2, 2)}, {"IACHAR", gnu(I4, 1, 2, 1)},
  {"IALL", gnu(IR::FIRST, 1, 3)}, {"IAND", gnu(IR::FIRST, 2, 2)},
  {"IANY", gnu(IR::FIRST, 1, 3)}, {"IARGC", gnu(I4, 0, 0)},
  {"IBCLR", gnu(IR::FIRST, 2, 2)}, {"IBITS", gnu(IR::FIRST, 3, 3)},
  {"IBSET", gnu(IR::FIRST, 2, 2)}, {"IEOR", gnu(IR::FIRST, 2, 2)},
  {"IERRNO", gnu(I4, 0, 0)}, {"IMAG", gnu(IR::PART, 1, 1, 0, PA::PASSABLE)},
  {"IMAGPART", gnu(IR::PART, 1, 1, 0, PA::PASSABLE)},
  {"INT2", gnu(I2, 1, 1, 0, PA::EXTERNAL)},
  {"INT8", gnu(I8, 1, 1, 0, PA::EXTERNAL)}, {"IOR", gnu(IR::FIRST, 2, 2)},
  {"IPARITY", gnu(IR::FIRST, 1, 3)}, {"IRAND", declarable(I4, 0, 1)},
  {"ISATTY", gnu(L4, 1, 1)}, {"ISHFT", gnu(IR::FIRST, 2, 2)},
  {"ISHFTC", gnu(IR::FIRST, 2, 3, 0, PA::PROCEDURE)},
  {"ISNAN", declarable(L4, 1, 1)}, {"IS_CONTIGUOUS", gnu(L4, 1, 1)},
  {"IS_IOSTAT_END", declarable(L4, 1, 1)},
  {"IS_IOSTAT_EOR", declarable(L4, 1, 1)}, {"KILL", declarable(I4, 2, 2)},
  {"KIND", gnu(I4, 1, 1)}, {"LBOUND", gnu(I4, 1, 3, 2)},
  {"LEADZ", declarable(I4, 1, 1)}, {"LEN_TRIM", gnu(I4, 1, 2, 1)},
  {"LGAMMA", gnu(IR::FIRST, 1, 1)}, {"LINK", gnu(I4, 2, 2)},
  {"LNBLNK", gnu(I4, 1, 2, 1)}, {"LOC", gnu(I8, 1, 1, 0, PA::PROCEDURE)},
  {"LOGICAL", gnu(L4, 1, 2, 1)}, {"LOG_GAMMA", gnu(IR::FIRST, 1, 1)},
  {"LSHIFT", gnu(IR::FIRST, 2, 2)}, {"LSTAT", gnu(I4, 2, 2)},
  {"MALLOC", declarable(I8, 1, 1)}, {"MASKL", gnu(I4, 1, 2, 1)},
  {"MASKR", gnu(I4, 1, 2, 1)},
  {"MATMUL", extension(IR::MATRIX, I1, 2, 2, 0, PA::NONE)},
  {"MAXEXPONENT", gnu(I4, 1, 1)}, {"MAXLOC", gnu(I4, 1, 5, 3)},
  {"MAXVAL", gnu(IR::FIRST, 1, 3)}, {"MCLOCK", gnu(I4, 0, 0)},
  {"MCLOCK8", gnu(I8, 0, 0)}, {"MERGE", gnu(IR::FIRST, 3, 3)},
  {"MERGE_BITS", gnu(IR::FIRST, 3, 3)}, {"MINEXPONENT", gnu(I4, 1, 1)},
  {"MINLOC", gnu(I4, 1, 5, 3)}, {"MINVAL", gnu(IR::FIRST, 1, 3)},
  {"MODULO", gnu(IR::SAME, 2, 2)}, {"NEAREST", gnu(IR::FIRST, 2, 2)},
  {"NEW_LINE", gnu(CH, 1, 1)}, {"NORM2", gnu(IR::FIRST, 1, 2)},
  {"NOT", gnu(IR::FIRST, 1, 1)}, {"OR", gnu(IR::FIRST, 2, 2)},
  {"OUT_OF_RANGE", gnu(L4, 2, 3)}, {"PACK", gnu(IR::FIRST, 2, 3)},
  {"PARITY", gnu(IR::FIRST, 1, 2)}, {"POPCNT", declarable(I4, 1, 1)},
  {"POPPAR", declarable(I4, 1, 1)}, {"PRECISION", gnu(I4, 1, 1)},
  {"PRODUCT", gnu(IR::FIRST, 1, 3)}, {"RADIX", gnu(I4, 1, 1)},
  {"RAN", declarable(R4, 0, 1)}, {"RAND", declarable(R4, 0, 1)},
  {"RANGE", gnu(I4, 1, 1, 0, PA::EXTERNAL)}, {"RANK", gnu(I4, 1, 1)},
  {"REALPART", gnu(IR::PART, 1, 1)}, {"RENAME", gnu(I4, 2, 2)},
  {"REPEAT", gnu(STR, 2, 2)}, {"RESHAPE", gnu(IR::FIRST, 2, 4)},
  {"RRSPACING", gnu(IR::FIRST, 1, 1)}, {"RSHIFT", gnu(IR::FIRST, 2, 2)},
  {"SCALE", gnu(IR::FIRST, 2, 2)}, {"SCAN", gnu(I4, 2, 4, 3)},
  {"SECNDS", gnu(R4, 1, 1)}, {"SECOND", gnu(R4, 0, 0)},
  {"SELECTED_CHAR_KIND", declarable(I4, 1, 1)},
  {"SELECTED_INT_KIND", declarable(I4, 1, 1)},
  {"SELECTED_LOGICAL_KIND", declarable(I4, 1, 1)},
  {"SELECTED_REAL_KIND", declarable(I4, 0, 3)},
  {"SET_EXPONENT", gnu(IR::FIRST, 2, 2)},
  {"SHAPE", gnu(I4, 1, 2, 1, PA::PROCEDURE)}, {"SHIFTA", gnu(IR::FIRST, 2, 2)},
  {"SHIFTL", gnu(IR::FIRST, 2, 2)}, {"SHIFTR", gnu(IR::FIRST, 2, 2)},
  {"SIGNAL", gnu(I4, 2, 2, 0, PA::PROCEDURE)}, {"SIND", gnu(IR::FIRST, 1, 1)},
  {"SINPI", gnu(IR::FIRST, 1, 1)}, {"SIZE", gnu(I4, 1, 3, 2)},
  {"SIZEOF", gnu(I8, 1, 1)}, {"SPACING", gnu(IR::FIRST, 1, 1)},
  {"SPREAD", gnu(IR::FIRST, 3, 3)}, {"STAT", gnu(I4, 2, 2)},
  {"STORAGE_SIZE", gnu(I4, 1, 2, 1)}, {"SUM", gnu(IR::FIRST, 1, 3)},
  {"SYMLNK", gnu(I4, 2, 2)}, {"SYSTEM", gnu(I4, 1, 1)},
  {"TAND", gnu(IR::FIRST, 1, 1)}, {"TANPI", gnu(IR::FIRST, 1, 1)},
  {"TIME", gnu(I4, 0, 0)}, {"TIME8", gnu(I8, 0, 0)},
  {"TINY", gnu(IR::FIRST, 1, 1)}, {"TRAILZ", declarable(I4, 1, 1)},
  {"TRANSFER", gnu(IR::OTHER, 2, 3, 0, PA::PROCEDURE)},
  {"TRANSPOSE", gnu(IR::FIRST, 1, 1)}, {"TRIM", gnu(STR, 1, 1)},
  {"TTYNAM", gnu(STR, 1, 1)}, {"UBOUND", gnu(I4, 1, 3, 2)},
  {"UMASK", gnu(IR::FIRST, 1, 1)}, {"UNLINK", gnu(I4, 1, 1)},
  {"UNPACK", gnu(IR::FIRST, 3, 3)}, {"VERIFY", gnu(I4, 2, 4, 3)},
  {"XOR", gnu(IR::FIRST, 2, 2)}, {"ZABS", gnu(R8, 1, 1, 0, PA::PASSABLE)},
  {"ZCOS", gnu(C16, 1, 1, 0, PA::PASSABLE)}, {"ZCOTAN", gnu(C16, 1, 1)},
  {"ZEXP", gnu(C16, 1, 1, 0, PA::PASSABLE)},
  {"ZLOG", gnu(C16, 1, 1, 0, PA::PASSABLE)},
  {"ZSIN", gnu(C16, 1, 1, 0, PA::PASSABLE)},
  {"ZSQRT", gnu(C16, 1, 1, 0, PA::PASSABLE)},
}};
static_assert(s::ranges::is_sorted(GNU_RESULTS, {}, &NamedIntrinsic::name));

// The argument types of some extension functions, blank separated, as
// gfortran accepted them when every combination of up to three types was
// probed. What the three domains cannot express is not checked: MERGE of
// two lengths, EOSHIFT's BOUNDARY, DOT_PRODUCT of LOGICAL and INTEGER.
struct ArgTypes {
  s::string_view names;
  s::uint8_t first;
  s::uint8_t second = 0;
  s::uint8_t third = 0;
  s::uint8_t size = 0;       // kind of the arguments (IntrinsicInfo::arg_size)
  s::uint8_t same_kind = 0;
};

constexpr s::array<ArgTypes, 35> GNU_ARG_TYPES = {{
  {"ACCESS ADJUSTL ADJUSTR CHDIR CHMOD FGET FPUT GETCWD HOSTNM IACHAR "
   "LEN_TRIM LINK LNBLNK NEW_LINE RENAME SELECTED_CHAR_KIND SYMLNK SYSTEM "
   "TRIM UNLINK", CHR},
  {"REPEAT LSTAT STAT", CHR, INT}, {"SCAN VERIFY", CHR, CHR, LOG},
  {"ACHAR BGE BGT BIT_SIZE BLE BLT BTEST CTIME DFLOAT DSHIFTL DSHIFTR FNUM "
   "FSTAT FTELL IBCLR IBITS IBSET ISATTY ISHFT IS_IOSTAT_END IS_IOSTAT_EOR "
   "KILL LEADZ LSHIFT MALLOC MASKL MASKR NOT POPCNT POPPAR RSHIFT "
   "SELECTED_INT_KIND SELECTED_LOGICAL_KIND SELECTED_REAL_KIND SHIFTA "
   "SHIFTL SHIFTR TRAILZ TTYNAM UMASK", INT},
  {"IAND IEOR IOR", INT, INT, INT, 0, 2}, {"MERGE_BITS", INT, INT, INT, 0, 3},
  {"AND OR XOR", INT | LOG, INT | LOG, 0, 0, 2},
  {"FGETC FPUTC", INT, CHR}, {"SIGNAL", INT, ANY}, {"ISHFTC", INT, INT, INT},
  {"IRAND RAN RAND", INT, 0, 0, 4},
  {"BESJN BESSEL_JN BESSEL_YN BESYN DBESJN DBESYN", INT, REAL_ONLY, REAL_ONLY},
  {"ACOSD ACOSPI ALGAMA ASIND ASINPI BESJ0 BESJ1 BESSEL_J0 BESSEL_J1 "
   "BESSEL_Y0 BESSEL_Y1 BESY0 BESY1 CEILING COSD COSPI COTAND EPSILON ERF "
   "ERFC ERFC_SCALED EXPONENT FLOOR FRACTION GAMMA ISNAN LGAMMA LOG_GAMMA "
   "MAXEXPONENT MINEXPONENT NEAREST RRSPACING SIND SINPI SPACING TAND "
   "TANPI TINY", REAL_ONLY},
  {"NORM2 SCALE SET_EXPONENT", REAL_ONLY, INT},
  {"ATAN2D ATAN2PI ATAND ATANPI HYPOT", REAL_ONLY, REAL_ONLY, 0, 0, 2},
  {"DTIME ETIME SECNDS", REAL_ONLY, 0, 0, 4},
  {"DACOSD DACOSH DASIND DASINH DATAN2D DATAND DATANH DBESJ0 DBESJ1 DBESY0 "
   "DBESY1 DCOSD DCOTAN DCOTAND DERF DERFC DGAMMA DLGAMA DSIND DTAND",
   REAL_ONLY, 0, 0, 8},
  {"ACOSH ASINH ATANH COTAN PRECISION", FLOAT},
  {"IMAG IMAGPART REALPART", CPLX}, {"CCOTAN", CPLX, 0, 0, 8},
  {"CDABS CDCOS CDEXP CDLOG CDSIN CDSQRT ZABS ZCOS ZCOTAN ZEXP ZLOG ZSIN "
   "ZSQRT", CPLX, 0, 0, 16},
  {"COMPLEX DIGITS HUGE MODULO RADIX", INT_REAL},
  {"OUT_OF_RANGE", INT_REAL, INT_REAL, LOG},
  {"INT2 INT8 RANGE", NUMERIC}, {"LOGICAL", LOG},
  {"MERGE", ANY, ANY, LOG, 0, 2},
  {"ALL ANY COUNT PARITY", LOG, INT}, {"DOT_PRODUCT MATMUL", NUMERIC | LOG},
  {"IALL IANY IPARITY", INT, INT | LOG, LOG},
  {"MAXLOC MAXVAL MINLOC MINVAL", INT_REAL | CHR, INT | LOG, LOG},
  {"PRODUCT SUM", NUMERIC, INT | LOG, LOG},
  {"CSHIFT SPREAD", ANY, INT, INT}, {"PACK UNPACK", ANY, LOG, ANY},
  {"EOSHIFT LBOUND RESHAPE SIZE UBOUND", ANY, INT, ANY},
  {"TRANSFER", ANY, ANY, INT},
}};

// The first argument is an array.
constexpr s::string_view ARRAY_ARGUMENT =
    "ALL ANY COUNT CSHIFT DOT_PRODUCT DTIME EOSHIFT ETIME FINDLOC IALL IANY "
    "IPARITY IS_CONTIGUOUS LBOUND MATMUL MAXLOC MAXVAL MINLOC MINVAL NORM2 "
    "PACK PARITY PRODUCT RESHAPE SIZE SUM TRANSPOSE UBOUND UNPACK";

// A reference is not constant although its arguments are: gfortran rejected
// each in a PARAMETER value (LBOUND, SIZE and UBOUND of constant bounds are
// constant, Parser::inquiry).
constexpr s::string_view NOT_CONSTANT =
    "ACCESS ALL ANY CHDIR CHMOD COMMAND_ARGUMENT_COUNT COUNT CSHIFT CTIME "
    "DOT_PRODUCT DTIME EOSHIFT ETIME FDATE FGET FGETC FINDLOC FNUM FPUT "
    "FPUTC FSTAT FTELL GETCWD GETGID GETPID GETUID HOSTNM IALL IANY IARGC "
    "IERRNO IPARITY IRAND ISATTY IS_CONTIGUOUS KILL LBOUND LINK LOC LSTAT "
    "MALLOC MATMUL MAXLOC MAXVAL MCLOCK MCLOCK8 MINLOC MINVAL NORM2 PACK "
    "PARITY PRODUCT RAN RAND RENAME RESHAPE SECNDS SECOND SHAPE SIGNAL SIZE "
    "SPREAD STAT SUM SYMLNK SYSTEM TIME TIME8 TRANSPOSE TTYNAM UBOUND UMASK "
    "UNLINK UNPACK";

// IntrinsicInfo::inquiry, with LEN, and those that are IntrinsicInfo::model
constexpr s::string_view INQUIRY =
    "KIND LBOUND RANK SHAPE SIZE SIZEOF STORAGE_SIZE UBOUND";
constexpr s::string_view MODEL_INQUIRY =
    "BIT_SIZE DIGITS EPSILON HUGE MAXEXPONENT MINEXPONENT PRECISION RADIX "
    "RANGE TINY";

constexpr s::array<NamedIntrinsic, 233> GNU_INTRINSICS = [] {
  s::array<NamedIntrinsic, 233> entries = GNU_RESULTS;
  // applies set to the entries names lists; an unknown name does not compile
  auto each = [&](s::string_view names, auto set) {
    while (not names.empty()) {
      s::size_t end = s::min(names.find(' '), names.size());
      auto it = s::ranges::lower_bound(entries, names.substr(0, end), {},
                                       &NamedIntrinsic::name);
      if (it->name != names.substr(0, end)) throw "unknown intrinsic";
      set(it->info);
      names.remove_prefix(s::min(end + 1, names.size()));
    }
  };
  for (const ArgTypes& types : GNU_ARG_TYPES)
    each(types.names, [&](IntrinsicInfo& info) {
      info.domain = types.first;
      info.domain2 = types.second;
      info.domain3 = types.third;
      info.arg_size = types.size;
      info.same_kind = types.same_kind;
    });
  each(ARRAY_ARGUMENT, [](IntrinsicInfo& info) { info.array = true; });
  each(NOT_CONSTANT, [](IntrinsicInfo& info) { info.constant = false; });
  each(INQUIRY, [](IntrinsicInfo& info) { info.inquiry = true; });
  each(MODEL_INQUIRY, [](IntrinsicInfo& info) {
    info.inquiry = true;
    info.model = true;
  });
  return entries;
}();

constexpr DummyInfo value(
    s::string_view name,
    s::uint8_t domain,
    s::uint8_t kinds = 0)
{
  return {name, domain, kinds, 0, DU::VALUE, false, false, 0};
}

constexpr DummyInfo variable(
    s::string_view name,
    s::uint8_t domain,
    s::uint8_t kinds = 0)
{
  return {name, domain, kinds, 0, DU::VARIABLE, false, false, 0};
}

constexpr DummyInfo array(
    s::string_view name,
    s::uint8_t domain,
    s::uint8_t kinds,
    s::uint8_t elements,
    DU use = DU::VARIABLE)
{
  return {name, domain, kinds, elements, use, false, false, 0};
}

constexpr DummyInfo result(
    s::string_view name,
    s::uint8_t domain,
    s::uint8_t kinds = 0)
{
  return {name, domain, kinds, 0, DU::RESULT, false, false, 0};
}

constexpr DummyInfo optional(DummyInfo dummy, s::int8_t missing = 0) {
  dummy.optional = true;
  dummy.missing = missing;
  return dummy;
}

// The keywords were probed; IntrinsicInfo has the types.
constexpr DummyInfo DIM = optional(value("DIM", INT));
constexpr DummyInfo MASK = optional(value("MASK", LOG));
constexpr DummyInfo KIND = optional(value("KIND", INT));
constexpr DummyInfo BACK = optional(value("BACK", LOG));
constexpr DummyInfo OF_NUMBERS[] = {value("ARRAY", ANY), DIM, MASK};
constexpr DummyInfo OF_MASK[] = {value("MASK", LOG), DIM, KIND};
constexpr DummyInfo OF_EXTREME[] = {
  value("ARRAY", ANY), DIM, MASK, KIND, BACK,
};
constexpr DummyInfo OF_VALUE[] = {
  value("ARRAY", ANY), value("VALUE", ANY), DIM, MASK, KIND, BACK,
};
constexpr DummyInfo OF_NORM[] = {value("X", REAL_ONLY), DIM};
constexpr DummyInfo OF_VECTORS[] = {
  value("VECTOR_A", ANY), value("VECTOR_B", ANY),
};
constexpr DummyInfo OF_MATRICES[] = {
  value("MATRIX_A", ANY), value("MATRIX_B", ANY),
};
constexpr DummyInfo OF_MATRIX[] = {value("MATRIX", ANY)};
constexpr DummyInfo OF_BOUNDS[] = {value("ARRAY", ANY), DIM, KIND};
constexpr DummyInfo OF_SHAPE[] = {value("SOURCE", ANY), KIND};
constexpr DummyInfo OF_RESHAPE[] = {
  value("SOURCE", ANY), value("SHAPE", INT), optional(value("PAD", ANY)),
  optional(value("ORDER", INT)),
};
constexpr DummyInfo OF_SPREAD[] = {
  value("SOURCE", ANY), value("DIM", INT), value("NCOPIES", INT),
};
constexpr DummyInfo OF_PACK[] = {
  value("ARRAY", ANY), value("MASK", LOG), optional(value("VECTOR", ANY)),
};
constexpr DummyInfo OF_UNPACK[] = {
  value("VECTOR", ANY), value("MASK", LOG), value("FIELD", ANY),
};
constexpr DummyInfo OF_CSHIFT[] = {
  value("ARRAY", ANY), value("SHIFT", INT), DIM,
};
constexpr DummyInfo OF_EOSHIFT[] = {
  value("ARRAY", ANY), value("SHIFT", INT), optional(value("BOUNDARY", ANY)),
  DIM,
};
constexpr DummyInfo OF_TRANSFER[] = {
  value("SOURCE", ANY), value("MOLD", ANY), optional(value("SIZE", INT)),
};

// The keywords of the arguments of the other functions that take a fixed number
// of them, probed with every name in gfortran 16's f951. ATAN and its like take
// X alone, too (Parser::parse_arg_list).
struct Keywords {
  s::string_view keywords;
  s::string_view names;
};

constexpr Keywords KEYWORDS[] = {
  {"X",
   "ACOS ACOSD ACOSH ACOSPI ALGAMA ALOG ALOG10 ASIN ASIND ASINH ASINPI ATANH "
   "BESJ0 BESJ1 BESSEL_J0 BESSEL_J1 BESSEL_Y0 BESSEL_Y1 BESY0 BESY1 CCOS "
   "CCOTAN CDCOS CDEXP CDLOG CDSIN CDSQRT CEXP CLOG COS COSD COSH COSPI "
   "COTAN COTAND CSIN CSQRT DACOS DACOSD DACOSH DASIN DASIND DASINH DATAN "
   "DATAND DATANH DBESJ0 DBESJ1 DBESY0 DBESY1 DCOS DCOSD DCOSH DCOTAN "
   "DCOTAND DERF DERFC DEXP DGAMMA DIGITS DLGAMA DLOG DLOG10 DSIN DSIND "
   "DSINH DSQRT DTAN DTAND DTANH DTIME EPSILON ERF ERFC ERFC_SCALED ETIME "
   "EXP EXPONENT FRACTION GAMMA HUGE ISNAN KIND LGAMMA LOC LOG LOG10 "
   "LOG_GAMMA MAXEXPONENT MINEXPONENT PRECISION RADIX RANGE RRSPACING SECNDS "
   "SIN SIND SINH SINPI SIZEOF SPACING SQRT TAN TAND TANH TANPI TINY ZCOS "
   "ZCOTAN ZEXP ZLOG ZSIN ZSQRT"},
  {"A",
   "ABS CABS CDABS DABS DBLE DFLOAT DINT DNINT DREAL FLOAT IABS IDINT IDNINT "
   "IFIX INT2 INT8 NEW_LINE RANK REALPART SNGL ZABS"},
  {"I",
   "BIT_SIZE IRAND IS_IOSTAT_END IS_IOSTAT_EOR LEADZ NOT POPCNT POPPAR RAN "
   "RAND TRAILZ"},
  {"Z", "AIMAG CONJG DCONJG DIMAG IMAG IMAGPART"},
  {"C", "FGET FPUT GETCWD HOSTNM"}, {"UNIT", "FNUM FTELL ISATTY TTYNAM"},
  {"STRING", "ADJUSTL ADJUSTR TRIM"}, {"NAME", "CHDIR SELECTED_CHAR_KIND"},
  {"R", "SELECTED_INT_KIND SELECTED_LOGICAL_KIND"}, {"TIME", "CTIME"},
  {"SIZE", "MALLOC"}, {"COMMAND", "SYSTEM"}, {"MASK", "UMASK"},
  {"PATH", "UNLINK"}, {"I J", "AND BGE BGT BLE BLT IAND IEOR IOR OR XOR"},
  {"A KIND", "AINT ANINT CEILING FLOOR INT NINT REAL STORAGE_SIZE"},
  {"Y X", "ATAN ATAN2 ATAN2D ATAN2PI ATAND ATANPI DATAN2 DATAN2D"},
  {"X Y", "COMPLEX DCMPLX DDIM DIM DPROD HYPOT IDIM"},
  {"N X", "BESJN BESSEL_JN BESSEL_YN BESYN DBESJN DBESYN"},
  {"I SHIFT", "ISHFT LSHIFT RSHIFT SHIFTA SHIFTL SHIFTR"},
  {"I KIND", "ACHAR CHAR MASKL MASKR"}, {"A P", "AMOD DMOD MOD MODULO"},
  {"STRING_A STRING_B", "LGE LGT LLE LLT"}, {"I POS", "BTEST IBCLR IBSET"},
  {"A B", "DSIGN ISIGN SIGN"}, {"STRING KIND", "LEN LEN_TRIM LNBLNK"},
  {"PATH1 PATH2", "LINK RENAME SYMLNK"}, {"NAME MODE", "ACCESS CHMOD"},
  {"UNIT C", "FGETC FPUTC"}, {"C KIND", "IACHAR ICHAR"},
  {"NAME VALUES", "LSTAT STAT"}, {"X I", "SCALE SET_EXPONENT"},
  {"UNIT VALUES", "FSTAT"}, {"PID SIG", "KILL"}, {"L KIND", "LOGICAL"},
  {"X S", "NEAREST"}, {"STRING NCOPIES", "REPEAT"},
  {"NUMBER HANDLER", "SIGNAL"}, {"I J SHIFT", "DSHIFTL DSHIFTR"},
  {"X Y KIND", "CMPLX"}, {"I POS LEN", "IBITS"}, {"I SHIFT SIZE", "ISHFTC"},
  {"TSOURCE FSOURCE MASK", "MERGE"}, {"I J MASK", "MERGE_BITS"},
  {"X MOLD ROUND", "OUT_OF_RANGE"}, {"P R RADIX", "SELECTED_REAL_KIND"},
  {"STRING SET BACK KIND", "SCAN VERIFY"},
  {"STRING SUBSTRING BACK KIND", "INDEX"},
};

// The number of name in the blank separated list.
constexpr s::optional<s::size_t> word_index(
    s::string_view list,
    s::string_view name)
{
  for (s::size_t i = 0; not list.empty(); ++i) {
    s::size_t end = s::min(list.find(' '), list.size());
    if (list.substr(0, end) == name) return i;
    list.remove_prefix(s::min(end + 1, list.size()));
  }
  return s::nullopt;
}

constexpr DummyInfo STATUS = optional(result("STATUS", INT));
constexpr DummyInfo STATUS4 = optional(result("STATUS", INT, 4));
constexpr DummyInfo UNIT = value("UNIT", INT);

// Subroutines gfortran -std=legacy knows, sorted: each name was probed as
// INTRINSIC NAME then CALL NAME (the candidates are the lowercase names in
// gfortran 16's f951, as for GNU_INTRINSICS); a CALL of one that is not
// EXTERNAL is no reference to a global name. The keywords and kinds of the
// arguments were probed too (ADR-058).
constexpr SubroutineInfo SUBROUTINES[] = {
  {"ABORT", {}},
  {"ALARM", {value("SECONDS", INT), value("HANDLER", INT), STATUS4}},
  {"BACKTRACE", {}},
  {"CHDIR", {value("NAME", CHR), STATUS}},
  {"CHMOD", {value("NAME", CHR), value("MODE", CHR), STATUS}},
  {"CPU_TIME", {result("TIME", REAL_ONLY)}},
  {"CTIME", {value("TIME", INT), variable("RESULT", CHR)}},
  {"DATE_AND_TIME",
   {optional(variable("DATE", CHR)), optional(variable("TIME", CHR)),
    optional(variable("ZONE", CHR)),
    optional(array("VALUES", INT, 2 + 4 + 8, 8))}},
  {"DTIME", {array("VALUES", REAL_ONLY, 4, 2), result("TIME", REAL_ONLY, 4)}},
  {"ETIME", {array("VALUES", REAL_ONLY, 4, 2), result("TIME", REAL_ONLY, 4)}},
  {"EXECUTE_COMMAND_LINE",
   {value("COMMAND", CHR), optional(value("WAIT", LOG, 4), 1),
    optional(variable("EXITSTAT", INT, 4)),
    optional(variable("CMDSTAT", INT, 4)),
    optional(variable("CMDMSG", CHR))}},
  {"EXIT", {optional(value("STATUS", INT))}},
  {"FDATE", {variable("DATE", CHR)}},
  {"FGET", {variable("C", CHR), STATUS4}},
  {"FGETC", {UNIT, variable("C", CHR), STATUS4}},
  {"FLUSH", {optional(UNIT, -1)}},
  {"FPUT", {value("C", CHR), STATUS4}},
  {"FPUTC", {UNIT, value("C", CHR), STATUS4}},
  {"FREE", {value("PTR", INT)}},
  {"FSEEK", {UNIT, value("OFFSET", INT), value("WHENCE", INT), STATUS4}},
  {"FSTAT", {UNIT, array("VALUES", INT, 4 + 8, 13), STATUS}},
  {"FTELL", {UNIT, result("OFFSET", INT)}},
  {"GERROR", {variable("RESULT", CHR)}},
  {"GETARG", {value("POS", INT, 1 + 2 + 4), variable("VALUE", CHR)}},
  {"GETCWD", {variable("COUNT", CHR), STATUS}},
  {"GETENV", {value("NAME", CHR), variable("VALUE", CHR)}},
  {"GETLOG", {variable("COUNT", CHR)}},
  {"GET_COMMAND",
   {optional(variable("COMMAND", CHR)), optional(variable("LENGTH", INT, 4)),
    optional(variable("STATUS", INT, 4))}},
  {"GET_COMMAND_ARGUMENT",
   {value("NUMBER", INT, 4), optional(variable("VALUE", CHR)),
    optional(variable("LENGTH", INT, 4)),
    optional(variable("STATUS", INT, 4))}},
  {"GET_ENVIRONMENT_VARIABLE",
   {value("NAME", CHR), optional(variable("VALUE", CHR)),
    optional(variable("LENGTH", INT, 4)),
    optional(variable("STATUS", INT, 4)),
    optional(value("TRIM_NAME", LOG, 4), 1)}},
  {"GMTIME", {value("TIME", INT, 4), array("VALUES", INT, 4, 9)}},
  {"HOSTNM", {variable("COUNT", CHR), STATUS}},
  {"IDATE", {array("VALUES", INT, 4, 3)}},
  {"ITIME", {array("VALUES", INT, 4, 3)}},
  {"KILL", {value("PID", INT), value("SIG", INT), STATUS}},
  {"LINK", {value("PATH1", CHR), value("PATH2", CHR), STATUS}},
  {"LSTAT", {value("NAME", CHR), array("VALUES", INT, 4 + 8, 13), STATUS}},
  {"LTIME", {value("TIME", INT, 4), array("VALUES", INT, 4, 9)}},
  {"MVBITS",
   {value("FROM", INT), value("FROMPOS", INT), value("LEN", INT),
    variable("TO", INT), value("TOPOS", INT)}},
  {"PERROR", {value("STRING", CHR)}},
  {"RANDOM_INIT", {value("REPEATABLE", LOG), value("IMAGE_DISTINCT", LOG)}},
  {"RANDOM_NUMBER",
   {{"HARVEST", REAL_ONLY, 4 + 8, 0, DU::VARIABLE, false, true, 0}}},
  {"RANDOM_SEED",
   {optional(result("SIZE", INT, 4)),
    optional(array("PUT", INT, 4, 8, DU::INPUT)),
    optional(array("GET", INT, 4, 8))}},
  {"RENAME", {value("PATH1", CHR), value("PATH2", CHR), STATUS}},
  {"SECOND", {result("TIME", REAL_ONLY)}},
  {"SIGNAL", {value("NUMBER", INT), value("HANDLER", INT), STATUS}},
  {"SLEEP", {value("SECONDS", INT)}},
  {"SPLIT",
   {value("STRING", CHR), value("SET", CHR), variable("POS", INT),
    optional(value("BACK", LOG))}},
  {"SRAND", {value("SEED", INT)}},
  {"STAT", {value("NAME", CHR), array("VALUES", INT, 4 + 8, 13), STATUS}},
  {"SYMLNK", {value("PATH1", CHR), value("PATH2", CHR), STATUS}},
  {"SYSTEM", {value("COMMAND", CHR), STATUS4}},
  {"SYSTEM_CLOCK",
   {optional(result("COUNT", INT)), optional(result("COUNT_RATE", INT_REAL)),
    optional(result("COUNT_MAX", INT))}},
  {"TTYNAM", {UNIT, variable("NAME", CHR)}},
  {"UMASK", {value("MASK", INT), optional(result("OLD", INT))}},
  {"UNLINK", {value("PATH", CHR), STATUS}},
};
static_assert(s::ranges::is_sorted(SUBROUTINES, {}, &SubroutineInfo::name));

// gfortran rejects every CALL of these in a program without ALLOCATABLE
// arrays and coarrays.
constexpr s::array<s::string_view, 18> UNUSABLE_SUBROUTINES = {
  "ATOMIC_ADD", "ATOMIC_AND", "ATOMIC_CAS", "ATOMIC_DEFINE",
  "ATOMIC_FETCH_ADD", "ATOMIC_FETCH_AND", "ATOMIC_FETCH_OR",
  "ATOMIC_FETCH_XOR", "ATOMIC_OR", "ATOMIC_REF", "ATOMIC_XOR",
  "CO_BROADCAST", "CO_MAX", "CO_MIN", "CO_REDUCE", "CO_SUM", "EVENT_QUERY",
  "MOVE_ALLOC",
};
static_assert(s::ranges::is_sorted(UNUSABLE_SUBROUTINES));

} // namespace

const char* type_keyword(TY type) {
  switch (type) {
  case TY::INTEGER:   return "INTEGER";
  case TY::REAL:      return "REAL";
  case TY::DOUBLE:    return "DOUBLE PRECISION";
  case TY::COMPLEX:   return "COMPLEX";
  case TY::CHARACTER: return "CHARACTER";
  case TY::LOGICAL:   return "LOGICAL";
  default:            return "type";
  }
}

s::string type_text(FunType type) {
  s::string text = type_keyword(type.type);
  if (type.type == TY::CHARACTER)
    return text + (type.varlen ? "*(*)" : "*" + s::to_string(type.size));
  if (type.type != TY::DOUBLE and type.size != default_size(type.type))
    text += "*" + s::to_string(type.size);
  return text;
}

bool is_numeric(TY type) {
  return type == TY::INTEGER or is_real(type) or type == TY::COMPLEX;
}

bool assignable(TY to, TY from) {
  if ((to == TY::CHARACTER) != (from == TY::CHARACTER)) return false;
  return (to == TY::LOGICAL) == (from == TY::LOGICAL) or
         to == TY::INTEGER or from == TY::INTEGER;
}

// The same type takes the larger kind, INTEGER*n yields to the floating
// operand, REAL/DOUBLE compare by byte size (REAL*16 + DOUBLE is REAL*16),
// and COMPLEX is at least twice the real operand's size (COMPLEX + DOUBLE is
// COMPLEX*16).
FunType arith_type(FunType left, FunType right) {
  if (not is_numeric(left.type) or not is_numeric(right.type))
    return FunType(TY::UNKNOWN);
  if (left.type == right.type)
    return FunType(left.type, s::max(left.size, right.size));
  if (left.type == TY::COMPLEX or right.type == TY::COMPLEX) {
    FunType cplx = left.type == TY::COMPLEX ? left : right;
    FunType other = left.type == TY::COMPLEX ? right : left;
    s::size_t size = cplx.size;
    if (is_real(other.type)) size = s::max(size, 2 * other.size);
    return FunType(TY::COMPLEX, size);
  }
  if (left.type == TY::INTEGER) return right;
  if (right.type == TY::INTEGER) return left;
  return real_of_size(s::max(left.size, right.size));
}

// Two LOGICALs keep the larger kind (LOGICAL*1 .AND. LOGICAL*8 is
// LOGICAL*8); any other operand leaves the result UNKNOWN.
FunType logical_type(FunType left, FunType right) {
  if (left.type == TY::LOGICAL and right.type == TY::LOGICAL)
    return FunType(TY::LOGICAL, s::max(left.size, right.size));
  return FunType(TY::UNKNOWN);
}

FunType concat_type(FunType left, FunType right) {
  if (left.type != TY::CHARACTER or right.type != TY::CHARACTER)
    return FunType(TY::UNKNOWN);
  if (left.varlen or right.varlen)
    return FunType(TY::CHARACTER, VT::VARLEN);
  return FunType(TY::CHARACTER, left.size + right.size);
}

FunType sign_type(FunType operand) {
  return is_numeric(operand.type) ? operand : FunType(TY::UNKNOWN);
}

// REAL*8 is DOUBLE PRECISION; COMPLEX*16 stays COMPLEX of size 16 (DOUBLE
// COMPLEX maps to it).
s::optional<FunType> sized_type(TY type, s::size_t len) {
  bool valid = false;
  switch (type) {
  case TY::INTEGER: case TY::LOGICAL:
    valid = len == 1 or len == 2 or len == 4 or len == 8;

  break; case TY::REAL:
    valid = len == 4 or len == 8 or len == 16;

  break; case TY::COMPLEX:
    valid = len == 8 or len == 16 or len == 32;

  break; default:
    valid = false;
  }
  if (not valid) return s::nullopt;
  if (type == TY::REAL) return real_of_size(len);
  return FunType(type, len);
}

FunType real_of_size(s::size_t size) {
  return size == default_size(TY::DOUBLE)
      ? FunType(TY::DOUBLE) : FunType(TY::REAL, size);
}

s::size_t storage_alignment(FunType type) {
  if (type.type == TY::CHARACTER) return 1;
  if (type.type == TY::UNKNOWN) return 8;
  return type.type == TY::COMPLEX ? type.size / 2 : type.size;
}

s::optional<s::reference_wrapper<const IntrinsicInfo>> find_gnu_intrinsic(
    s::string_view name)
{
  s::string key = SymbolTable::key(name);
  auto it = s::ranges::lower_bound(GNU_INTRINSICS, s::string_view(key), {},
                                   &NamedIntrinsic::name);
  if (it == GNU_INTRINSICS.end() or it->name != key) return s::nullopt;
  return s::cref(it->info);
}

bool DummyInfo::accepts(FunType type) const {
  return (domain & bit(type.type)) != 0 and
         (kinds == 0 or type.type == TY::CHARACTER or
          (type.size <= 8 and (kinds & type.size) != 0));
}

bool is_shape_inquiry(s::string_view name) {
  return same_name(name, "SIZE") or same_name(name, "LBOUND") or
         same_name(name, "UBOUND") or same_name(name, "SIZEOF");
}

s::span<const DummyInfo> array_dummies(s::string_view name) {
  static constexpr struct {
    s::string_view name;
    s::span<const DummyInfo> dummies;
  } FUNCTIONS[] = {
    {"ALL", s::span(OF_MASK).first(2)}, {"ANY", s::span(OF_MASK).first(2)},
    {"COUNT", OF_MASK}, {"CSHIFT", OF_CSHIFT}, {"DOT_PRODUCT", OF_VECTORS},
    {"EOSHIFT", OF_EOSHIFT}, {"FINDLOC", OF_VALUE}, {"IALL", OF_NUMBERS},
    {"IANY", OF_NUMBERS}, {"IPARITY", OF_NUMBERS},
    {"IS_CONTIGUOUS", s::span(OF_NUMBERS).first(1)}, {"LBOUND", OF_BOUNDS},
    {"MATMUL", OF_MATRICES}, {"MAXLOC", OF_EXTREME}, {"MAXVAL", OF_NUMBERS},
    {"MINLOC", OF_EXTREME}, {"MINVAL", OF_NUMBERS}, {"NORM2", OF_NORM},
    {"PACK", OF_PACK}, {"PARITY", s::span(OF_MASK).first(2)},
    {"PRODUCT", OF_NUMBERS}, {"RESHAPE", OF_RESHAPE}, {"SHAPE", OF_SHAPE},
    {"SIZE", OF_BOUNDS}, {"SPREAD", OF_SPREAD}, {"SUM", OF_NUMBERS},
    {"TRANSFER", OF_TRANSFER}, {"TRANSPOSE", OF_MATRIX},
    {"UBOUND", OF_BOUNDS}, {"UNPACK", OF_UNPACK},
  };
  s::string key = SymbolTable::key(name);
  for (const auto& function : FUNCTIONS)
    if (function.name == key) return function.dummies;
  return {};
}

s::optional<s::size_t> argument_place(
    s::string_view name,
    s::string_view keyword)
{
  s::string key = SymbolTable::key(name);
  for (const Keywords& function : KEYWORDS)
    if (word_index(function.names, key))
      return word_index(function.keywords, SymbolTable::key(keyword));
  return s::nullopt;
}

s::optional<s::reference_wrapper<const SubroutineInfo>>
find_intrinsic_subroutine(s::string_view name)
{
  s::string key = SymbolTable::key(name);
  auto it = s::ranges::lower_bound(SUBROUTINES, s::string_view(key), {},
                                   &SubroutineInfo::name);
  if (it == s::end(SUBROUTINES) or it->name != key) return s::nullopt;
  return s::cref(*it);
}

bool is_gnu_intrinsic_subroutine(s::string_view name) {
  return find_intrinsic_subroutine(name) or
         s::ranges::binary_search(UNUSABLE_SUBROUTINES,
                                  s::string_view(SymbolTable::key(name)));
}

s::optional<s::reference_wrapper<const IntrinsicInfo>> find_intrinsic(
    s::string_view name)
{
  const umap<s::string, IntrinsicInfo>& table = intrinsic_table();
  auto it = table.find(SymbolTable::key(name));
  if (it == table.end()) return s::nullopt;
  return s::cref(it->second);
}

namespace {

// The bits of the types argument i of count may have. A reference with rule
// LAST and three arguments is BESSEL_JN(N1, N2, X), an array of orders.
s::uint8_t argument_domain(
    const IntrinsicInfo& info,
    s::size_t i,
    s::size_t count)
{
  if (info.rule == IR::LAST and i == 1 and count == 3) return INT;
  if (i == 1 and info.domain2 != 0) return info.domain2;
  if (i == 2 and info.domain3 != 0) return info.domain3;
  return info.domain;
}

const char* domain_text(s::uint8_t domain) {
  switch (domain) {
  case NUMERIC:   return "numeric";
  case INT_REAL:  return "INTEGER or REAL";
  case FLOAT:     return "REAL or COMPLEX";
  case REAL_ONLY: return "REAL";
  case INT:       return "INTEGER";
  case CPLX:      return "COMPLEX";
  case CHR:       return "CHARACTER";
  case LOG:       return "LOGICAL";
  case INT | LOG: return "INTEGER or LOGICAL";
  case NUMERIC | LOG: return "numeric or LOGICAL";
  case INT_REAL | CHR: return "INTEGER, REAL or CHARACTER";
  default:        return "of a supported type";
  }
}

} // namespace

s::string dummy_text(const DummyInfo& dummy) {
  s::string text = domain_text(dummy.domain);
  const char* separator = "*";
  for (int size : {1, 2, 4, 8}) {
    if ((dummy.kinds & size) == 0) continue;
    text += separator + s::to_string(size);
    separator = " or *";
  }
  return text;
}

bool intrinsic_accepts(
    const IntrinsicInfo& info,
    FunType type,
    s::size_t i,
    s::size_t count)
{
  if ((argument_domain(info, i, count) & bit(type.type)) == 0) return false;
  return info.arg_size == 0 or type.size == info.arg_size;
}

bool accepts_any(const IntrinsicInfo& info, s::size_t i, s::size_t count) {
  return argument_domain(info, i, count) == ANY;
}

s::string intrinsic_domain_text(
    const IntrinsicInfo& info,
    s::size_t i,
    s::size_t count)
{
  s::uint8_t domain = argument_domain(info, i, count);
  if (info.arg_size != 0) {
    // REAL and DOUBLE PRECISION are one type of two kinds
    if (domain == REAL_ONLY) return type_text(real_of_size(info.arg_size));
    for (TY type : {TY::INTEGER, TY::REAL, TY::DOUBLE, TY::COMPLEX})
      if (domain == bit(type))
        return type_text(FunType(type, info.arg_size));
  }
  return domain_text(domain);
}

bool same_type_args(const IntrinsicInfo& info, s::span<const FunType> args) {
  if (info.rule != IR::SAME and info.rule != IR::ABS) return true;
  s::optional<int> first;
  for (FunType arg : args) {
    if (not is_numeric(arg.type) and arg.type != TY::CHARACTER) continue;
    if (not first) first = type_class(arg.type);
    else if (*first != type_class(arg.type)) return false;
  }
  return true;
}

FunType intrinsic_result(
    const IntrinsicInfo& info,
    s::span<const FunType> args)
{
  if (info.rule == IR::FIXED) return info.fixed;
  if (info.rule == IR::OTHER or args.empty()) return FunType(TY::UNKNOWN);
  if (info.rule == IR::FIRST) return args.front();
  if (info.rule == IR::LAST) return args.back();
  for (FunType arg : args)
    if ((info.domain & bit(arg.type)) == 0) return FunType(TY::UNKNOWN);
  if (info.rule == IR::PART) {
    if (args.front().type == TY::COMPLEX)
      return real_of_size(args.front().size / 2);
    return FunType(TY::REAL);
  }
  if (info.rule == IR::PROMOTE or info.rule == IR::MATRIX) {
    // DOT_PRODUCT and MATMUL of LOGICAL arrays
    if (args.size() == 2 and args[0].type == TY::LOGICAL and
        args[1].type == TY::LOGICAL)
      return info.rule == IR::MATRIX ? FunType(TY::LOGICAL)
                                     : logical_type(args[0], args[1]);
    FunType least = info.fixed;
    for (FunType arg : args)
      least = arith_type(least, arg);
    return least;
  }
  FunType result = args.front();
  for (FunType arg : args.subspan(1)) {
    if (result.type != TY::CHARACTER or arg.type != TY::CHARACTER)
      result = arith_type(result, arg);
    // MAX and MIN: the length of the longest one
    else if (arg.varlen or (not result.varlen and arg.size > result.size))
      result = arg;
  }
  if (info.rule == IR::ABS and result.type == TY::COMPLEX)
    return real_of_size(result.size / 2);
  return result;
}

// HUGE, TINY and EPSILON of a REAL or DOUBLE PRECISION argument.
s::optional<double> model_value(s::string_view name, FunType type) {
  using Float = s::numeric_limits<float>;
  using Double = s::numeric_limits<double>;
  if (type.type != TY::DOUBLE and (type.type != TY::REAL or type.size != 4))
    return s::nullopt;
  bool one = type.type == TY::REAL;
  if (name == "HUGE") return one ? Float::max() : Double::max();
  if (name == "TINY") return one ? Float::min() : Double::min();
  if (name == "EPSILON") return one ? Float::epsilon() : Double::epsilon();
  return s::nullopt;
}

// BIT_SIZE, DIGITS, HUGE, RADIX, RANGE, PRECISION, MAXEXPONENT and
// MINEXPONENT of an argument of type: the parameters of gfortran's number
// models, a COMPLEX one's those of its parts.
s::optional<long long> model_number(s::string_view name, FunType type) {
  struct Model { int digits, range, precision, max, min; };
  s::size_t size = type.size;
  if (type.type == TY::INTEGER) {
    long long bits = static_cast<long long>(8 * size);
    if (name == "BIT_SIZE") return bits;
    if (name == "DIGITS") return bits - 1;
    if (name == "HUGE")
      return static_cast<long long>(~0ULL >> (65 - bits));
    if (name == "RANGE")
      return size == 1 ? 2 : size == 2 ? 4 : size == 4 ? 9 : 18;
  } else if (type.type == TY::REAL or type.type == TY::DOUBLE or
             type.type == TY::COMPLEX) {
    if (type.type == TY::COMPLEX) size /= 2;
    Model m = size == 4 ? Model{24, 37, 6, 128, -125}
            : size == 8 ? Model{53, 307, 15, 1024, -1021}
                        : Model{113, 4931, 33, 16384, -16381};
    if (name == "DIGITS") return m.digits;
    if (name == "RANGE") return m.range;
    if (name == "PRECISION") return m.precision;
    if (name == "MAXEXPONENT") return m.max;
    if (name == "MINEXPONENT") return m.min;
  } else {
    return s::nullopt;
  }
  if (name == "RADIX") return 2;
  return s::nullopt;
}

} // namespace f77i
