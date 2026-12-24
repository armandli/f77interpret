#include <typing.h>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>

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

bool is_real(TY type) { return type == TY::REAL or type == TY::DOUBLE; }

// INTEGER, REAL and DOUBLE (one gfortran type, two kinds), COMPLEX
int type_class(TY type) {
  return is_real(type) ? static_cast<int>(TY::REAL) : static_cast<int>(type);
}

// A fixed result type; the arguments may have any kind of domain's types.
IntrinsicInfo fixed(
    FunType type,
    s::uint8_t domain,
    s::uint8_t min_args = 1,
    s::uint8_t max_args = 1,
    s::uint8_t kind_index = 0)
{
  return IntrinsicInfo{
    type, IR::FIXED, domain, min_args, max_args, kind_index, 0, MANY_ARGS,
    false,
  };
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
  return IntrinsicInfo{
    FunType(TY::UNKNOWN), rule, domain, min_args, max_args, kind_index, 0,
    MANY_ARGS, same_kind,
  };
}

// Argument counts as gfortran -std=legacy checks them: the F77 ones plus
// the KIND argument of INT, NINT, ICHAR, LEN, INDEX, REAL, AINT, ANINT,
// CHAR and CMPLX, the BACK argument of INDEX and ATAN(Y, X) (Fortran 90 and
// 2008); the specific names take none (IFIX(2.0, 8): Too many arguments).
// Argument types as gfortran checks them: MAX0, AMAX1, DMAX1 and the other
// MAX and MIN specifics take any kind of their type (MAX1(D, R)).
const umap<s::string, IntrinsicInfo>& intrinsic_table() {
  constexpr s::uint8_t N = MANY_ARGS;
  const FunType I4(TY::INTEGER);
  const FunType R4(TY::REAL);
  const FunType R8(TY::DOUBLE);
  const FunType C8(TY::COMPLEX);
  const FunType C16(TY::COMPLEX, 16);
  auto index = [] {
    IntrinsicInfo info = fixed(TY::INTEGER, CHR, 2, 4, 3);
    info.checked = 2;  // BACK is LOGICAL
    return info;
  };
  static const umap<s::string, IntrinsicInfo> table = {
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
    {"MAX", generic(IR::SAME, INT_REAL, 2, N)},
    {"MIN", generic(IR::SAME, INT_REAL, 2, N)},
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
  return table;
}

// Functions gfortran -std=legacy knows beyond the F77 table, sorted: each
// was probed with a valid call under IMPLICIT NONE (the candidates are the
// lowercase names in gfortran 16's f951; subroutines, coarray inquiries
// and functions needing pointers, allocatables or optional dummies are
// left out).
constexpr s::array<s::string_view, 233> GNU_INTRINSICS = {
  "ACCESS", "ACHAR", "ACOSD", "ACOSH", "ACOSPI", "ADJUSTL", "ADJUSTR", "ALGAMA",
  "ALL", "AND", "ANY", "ASIND", "ASINH", "ASINPI", "ATAN2D", "ATAN2PI", "ATAND",
  "ATANH", "ATANPI", "BESJ0", "BESJ1", "BESJN", "BESSEL_J0", "BESSEL_J1",
  "BESSEL_JN", "BESSEL_Y0", "BESSEL_Y1", "BESSEL_YN", "BESY0", "BESY1", "BESYN",
  "BGE", "BGT", "BIT_SIZE", "BLE", "BLT", "BTEST", "CCOTAN", "CDABS", "CDCOS",
  "CDEXP", "CDLOG", "CDSIN", "CDSQRT", "CEILING", "CHDIR", "CHMOD",
  "COMMAND_ARGUMENT_COUNT", "COMPLEX", "COSD", "COSPI", "COTAN", "COTAND",
  "COUNT", "CSHIFT", "CTIME", "DACOSD", "DACOSH", "DASIND", "DASINH", "DATAN2D",
  "DATAND", "DATANH", "DBESJ0", "DBESJ1", "DBESJN", "DBESY0", "DBESY1",
  "DBESYN", "DCOSD", "DCOTAN", "DCOTAND", "DERF", "DERFC", "DFLOAT", "DGAMMA",
  "DIGITS", "DLGAMA", "DOT_PRODUCT", "DSHIFTL", "DSHIFTR", "DSIND", "DTAND",
  "DTIME", "EOSHIFT", "EPSILON", "ERF", "ERFC", "ERFC_SCALED", "ETIME",
  "EXPONENT", "FDATE", "FGET", "FGETC", "FINDLOC", "FLOOR", "FNUM", "FPUT",
  "FPUTC", "FRACTION", "FSTAT", "FTELL", "GAMMA", "GETCWD", "GETGID", "GETPID",
  "GETUID", "HOSTNM", "HUGE", "HYPOT", "IACHAR", "IALL", "IAND", "IANY",
  "IARGC", "IBCLR", "IBITS", "IBSET", "IEOR", "IERRNO", "IMAG", "IMAGPART",
  "INT2", "INT8", "IOR", "IPARITY", "IRAND", "ISATTY", "ISHFT", "ISHFTC",
  "ISNAN", "IS_CONTIGUOUS", "IS_IOSTAT_END", "IS_IOSTAT_EOR", "KILL", "KIND",
  "LBOUND", "LEADZ", "LEN_TRIM", "LGAMMA", "LINK", "LNBLNK", "LOC", "LOGICAL",
  "LOG_GAMMA", "LSHIFT", "LSTAT", "MALLOC", "MASKL", "MASKR", "MATMUL",
  "MAXEXPONENT", "MAXLOC", "MAXVAL", "MCLOCK", "MCLOCK8", "MERGE", "MERGE_BITS",
  "MINEXPONENT", "MINLOC", "MINVAL", "MODULO", "NEAREST", "NEW_LINE", "NORM2",
  "NOT", "OR", "OUT_OF_RANGE", "PACK", "PARITY", "POPCNT", "POPPAR",
  "PRECISION", "PRODUCT", "RADIX", "RAN", "RAND", "RANGE", "RANK", "REALPART",
  "RENAME", "REPEAT", "RESHAPE", "RRSPACING", "RSHIFT", "SCALE", "SCAN",
  "SECNDS", "SECOND", "SELECTED_CHAR_KIND", "SELECTED_INT_KIND",
  "SELECTED_LOGICAL_KIND", "SELECTED_REAL_KIND", "SET_EXPONENT", "SHAPE",
  "SHIFTA", "SHIFTL", "SHIFTR", "SIGNAL", "SIND", "SINPI", "SIZE", "SIZEOF",
  "SPACING", "SPREAD", "STAT", "STORAGE_SIZE", "SUM", "SYMLNK", "SYSTEM",
  "TAND", "TANPI", "TIME", "TIME8", "TINY", "TRAILZ", "TRANSFER", "TRANSPOSE",
  "TRIM", "TTYNAM", "UBOUND", "UMASK", "UNLINK", "UNPACK", "VERIFY", "XOR",
  "ZABS", "ZCOS", "ZCOTAN", "ZEXP", "ZLOG", "ZSIN", "ZSQRT",
};
static_assert(s::is_sorted(GNU_INTRINSICS.begin(), GNU_INTRINSICS.end()));

struct KindIndex {
  s::string_view name;
  s::uint8_t index;
};

// The GNU_INTRINSICS that take a KIND argument, sorted by name (every name
// was probed with KIND=8).
constexpr s::array<KindIndex, 20> GNU_KIND_INDEXES = {{
  {"ACHAR", 1}, {"CEILING", 1}, {"COUNT", 2}, {"FINDLOC", 4}, {"FLOOR", 1},
  {"IACHAR", 1}, {"LBOUND", 2}, {"LEN_TRIM", 1}, {"LNBLNK", 1},
  {"LOGICAL", 1}, {"MASKL", 1}, {"MASKR", 1}, {"MAXLOC", 3}, {"MINLOC", 3},
  {"SCAN", 3}, {"SHAPE", 1}, {"SIZE", 2}, {"STORAGE_SIZE", 1},
  {"UBOUND", 2}, {"VERIFY", 3},
}};
static_assert(s::ranges::is_sorted(GNU_KIND_INDEXES, {}, &KindIndex::name));

// Subroutines gfortran -std=legacy knows, sorted: each name was probed as
// INTRINSIC NAME then CALL NAME (the candidates are the lowercase names in
// gfortran 16's f951, as for GNU_INTRINSICS); a CALL of one that is not
// EXTERNAL is no reference to a global name.
constexpr s::array<s::string_view, 74> GNU_INTRINSIC_SUBROUTINES = {
  "ABORT", "ALARM", "ATOMIC_ADD", "ATOMIC_AND", "ATOMIC_CAS", "ATOMIC_DEFINE",
  "ATOMIC_FETCH_ADD", "ATOMIC_FETCH_AND", "ATOMIC_FETCH_OR", "ATOMIC_FETCH_XOR",
  "ATOMIC_OR", "ATOMIC_REF", "ATOMIC_XOR", "BACKTRACE", "CHDIR", "CHMOD",
  "CO_BROADCAST", "CO_MAX", "CO_MIN", "CO_REDUCE", "CO_SUM", "CPU_TIME",
  "CTIME", "DATE_AND_TIME", "DTIME", "ETIME", "EVENT_QUERY",
  "EXECUTE_COMMAND_LINE", "EXIT", "FDATE", "FGET", "FGETC", "FLUSH", "FPUT",
  "FPUTC", "FREE", "FSEEK", "FSTAT", "FTELL", "GERROR", "GETARG", "GETCWD",
  "GETENV", "GETLOG", "GET_COMMAND", "GET_COMMAND_ARGUMENT",
  "GET_ENVIRONMENT_VARIABLE", "GMTIME", "HOSTNM", "IDATE", "ITIME", "KILL",
  "LINK", "LSTAT", "LTIME", "MOVE_ALLOC", "MVBITS", "PERROR", "RANDOM_INIT",
  "RANDOM_NUMBER", "RANDOM_SEED", "RENAME", "SECOND", "SIGNAL", "SLEEP",
  "SPLIT", "SRAND", "STAT", "SYMLNK", "SYSTEM", "SYSTEM_CLOCK", "TTYNAM",
  "UMASK", "UNLINK",
};
static_assert(s::is_sorted(GNU_INTRINSIC_SUBROUTINES.begin(),
                           GNU_INTRINSIC_SUBROUTINES.end()));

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

bool is_gnu_intrinsic(s::string_view name) {
  s::string key = SymbolTable::key(name);
  return s::binary_search(GNU_INTRINSICS.begin(), GNU_INTRINSICS.end(),
                          s::string_view(key));
}

s::uint8_t gnu_kind_index(s::string_view name) {
  s::string key = SymbolTable::key(name);
  auto it = s::ranges::lower_bound(GNU_KIND_INDEXES, s::string_view(key), {},
                                   &KindIndex::name);
  return it != GNU_KIND_INDEXES.end() and it->name == key ? it->index : 0;
}

bool is_gnu_intrinsic_subroutine(s::string_view name) {
  s::string key = SymbolTable::key(name);
  return s::binary_search(GNU_INTRINSIC_SUBROUTINES.begin(),
                          GNU_INTRINSIC_SUBROUTINES.end(),
                          s::string_view(key));
}

s::optional<s::reference_wrapper<const IntrinsicInfo>> find_intrinsic(
    s::string_view name)
{
  const umap<s::string, IntrinsicInfo>& table = intrinsic_table();
  auto it = table.find(SymbolTable::key(name));
  if (it == table.end()) return s::nullopt;
  return s::cref(it->second);
}

bool intrinsic_accepts(const IntrinsicInfo& info, FunType type) {
  if ((info.domain & bit(type.type)) == 0) return false;
  return info.arg_size == 0 or type.size == info.arg_size;
}

s::string intrinsic_domain_text(const IntrinsicInfo& info) {
  if (info.arg_size != 0) {
    for (TY type : {TY::INTEGER, TY::REAL, TY::DOUBLE, TY::COMPLEX})
      if (info.domain == bit(type))
        return type_text(FunType(type, info.arg_size));
  }
  switch (info.domain) {
  case NUMERIC:   return "numeric";
  case INT_REAL:  return "INTEGER or REAL";
  case FLOAT:     return "REAL or COMPLEX";
  case REAL_ONLY: return "REAL";
  case INT:       return "INTEGER";
  case CPLX:      return "COMPLEX";
  case CHR:       return "CHARACTER";
  default:        return "of a supported type";
  }
}

bool same_type_args(const IntrinsicInfo& info, s::span<const FunType> args) {
  if (info.rule != IR::SAME and info.rule != IR::ABS) return true;
  s::optional<int> first;
  for (FunType arg : args) {
    if (not is_numeric(arg.type)) continue;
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
  if (args.empty()) return FunType(TY::UNKNOWN);
  for (FunType arg : args)
    if ((info.domain & bit(arg.type)) == 0) return FunType(TY::UNKNOWN);
  if (info.rule == IR::PART) {
    if (args.front().type == TY::COMPLEX)
      return real_of_size(args.front().size / 2);
    return FunType(TY::REAL);
  }
  FunType result = args.front();
  for (FunType arg : args.subspan(1))
    result = arith_type(result, arg);
  if (info.rule == IR::ABS and result.type == TY::COMPLEX)
    return real_of_size(result.size / 2);
  return result;
}

} // namespace f77i
