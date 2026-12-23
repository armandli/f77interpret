#include <typing.h>

#include <algorithm>
#include <string>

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

bool is_real(TY type) { return type == TY::REAL or type == TY::DOUBLE; }

// INTEGER, REAL and DOUBLE (one gfortran type, two kinds), COMPLEX
int type_class(TY type) {
  return is_real(type) ? static_cast<int>(TY::REAL) : static_cast<int>(type);
}

IntrinsicInfo fixed(
    FunType type,
    s::uint8_t min_args = 1,
    s::uint8_t max_args = 1,
    s::uint8_t kind_index = 0)
{
  return IntrinsicInfo{type, IR::FIXED, 0, min_args, max_args, kind_index};
}

IntrinsicInfo fixed(
    TY type,
    s::uint8_t min_args = 1,
    s::uint8_t max_args = 1,
    s::uint8_t kind_index = 0)
{
  return fixed(FunType(type), min_args, max_args, kind_index);
}

IntrinsicInfo generic(
    IR rule,
    s::uint8_t domain,
    s::uint8_t min_args = 1,
    s::uint8_t max_args = 1,
    s::uint8_t kind_index = 0)
{
  return IntrinsicInfo{
    FunType(TY::UNKNOWN), rule, domain, min_args, max_args, kind_index,
  };
}

// Argument counts as gfortran -std=legacy checks them: the F77 ones plus
// the KIND argument of INT, NINT, ICHAR, LEN, INDEX, REAL, AINT, ANINT,
// CHAR and CMPLX, the BACK argument of INDEX and ATAN(Y, X) (Fortran 90 and
// 2008); the specific names take none (IFIX(2.0, 8): Too many arguments).
const umap<s::string, IntrinsicInfo>& intrinsic_table() {
  constexpr s::uint8_t N = MANY_ARGS;
  static const umap<s::string, IntrinsicInfo> table = {
    {"INT", fixed(TY::INTEGER, 1, 2, 1)}, {"IFIX", fixed(TY::INTEGER)},
    {"IDINT", fixed(TY::INTEGER)}, {"NINT", fixed(TY::INTEGER, 1, 2, 1)},
    {"IDNINT", fixed(TY::INTEGER)}, {"ICHAR", fixed(TY::INTEGER, 1, 2, 1)},
    {"LEN", fixed(TY::INTEGER, 1, 2, 1)},
    {"INDEX", fixed(TY::INTEGER, 2, 4, 3)},
    {"IABS", fixed(TY::INTEGER)}, {"ISIGN", fixed(TY::INTEGER, 2, 2)},
    {"IDIM", fixed(TY::INTEGER, 2, 2)}, {"MAX0", fixed(TY::INTEGER, 2, N)},
    {"MIN0", fixed(TY::INTEGER, 2, N)}, {"MAX1", fixed(TY::INTEGER, 2, N)},
    {"MIN1", fixed(TY::INTEGER, 2, N)},
    {"FLOAT", fixed(TY::REAL)}, {"SNGL", fixed(TY::REAL)},
    {"AMAX0", fixed(TY::REAL, 2, N)}, {"AMIN0", fixed(TY::REAL, 2, N)},
    {"AMAX1", fixed(TY::REAL, 2, N)}, {"AMIN1", fixed(TY::REAL, 2, N)},
    {"ALOG", fixed(TY::REAL)}, {"ALOG10", fixed(TY::REAL)},
    {"AMOD", fixed(TY::REAL, 2, 2)}, {"CABS", fixed(TY::REAL)},
    {"DBLE", fixed(TY::DOUBLE)}, {"DPROD", fixed(TY::DOUBLE, 2, 2)},
    {"DABS", fixed(TY::DOUBLE)}, {"DSQRT", fixed(TY::DOUBLE)},
    {"DEXP", fixed(TY::DOUBLE)}, {"DLOG", fixed(TY::DOUBLE)},
    {"DLOG10", fixed(TY::DOUBLE)}, {"DSIN", fixed(TY::DOUBLE)},
    {"DCOS", fixed(TY::DOUBLE)}, {"DTAN", fixed(TY::DOUBLE)},
    {"DASIN", fixed(TY::DOUBLE)}, {"DACOS", fixed(TY::DOUBLE)},
    {"DATAN", fixed(TY::DOUBLE)}, {"DATAN2", fixed(TY::DOUBLE, 2, 2)},
    {"DSINH", fixed(TY::DOUBLE)}, {"DCOSH", fixed(TY::DOUBLE)},
    {"DTANH", fixed(TY::DOUBLE)}, {"DMOD", fixed(TY::DOUBLE, 2, 2)},
    {"DSIGN", fixed(TY::DOUBLE, 2, 2)}, {"DDIM", fixed(TY::DOUBLE, 2, 2)},
    {"DINT", fixed(TY::DOUBLE)}, {"DNINT", fixed(TY::DOUBLE)},
    {"DMAX1", fixed(TY::DOUBLE, 2, N)}, {"DMIN1", fixed(TY::DOUBLE, 2, N)},
    {"DIMAG", fixed(TY::DOUBLE)}, {"DREAL", fixed(TY::DOUBLE)},
    {"CMPLX", fixed(TY::COMPLEX, 1, 3, 2)}, {"CSQRT", fixed(TY::COMPLEX)},
    {"CEXP", fixed(TY::COMPLEX)}, {"CLOG", fixed(TY::COMPLEX)},
    {"CSIN", fixed(TY::COMPLEX)}, {"CCOS", fixed(TY::COMPLEX)},
    {"DCMPLX", fixed(FunType(TY::COMPLEX, 16), 1, 2)},
    {"DCONJG", fixed(FunType(TY::COMPLEX, 16))},
    {"CHAR", fixed(TY::CHARACTER, 1, 2)},
    {"LGE", fixed(TY::LOGICAL, 2, 2)}, {"LGT", fixed(TY::LOGICAL, 2, 2)},
    {"LLE", fixed(TY::LOGICAL, 2, 2)}, {"LLT", fixed(TY::LOGICAL, 2, 2)},
    {"ABS", generic(IR::ABS, NUMERIC)},
    {"MOD", generic(IR::SAME, INT_REAL, 2, 2)},
    {"SIGN", generic(IR::SAME, INT_REAL, 2, 2)},
    {"DIM", generic(IR::SAME, INT_REAL, 2, 2)},
    {"MAX", generic(IR::SAME, INT_REAL, 2, N)},
    {"MIN", generic(IR::SAME, INT_REAL, 2, N)},
    {"AINT", generic(IR::SAME, REAL_ONLY, 1, 2, 1)},
    {"ANINT", generic(IR::SAME, REAL_ONLY, 1, 2, 1)},
    {"LOG10", generic(IR::SAME, REAL_ONLY)},
    {"ATAN2", generic(IR::SAME, REAL_ONLY, 2, 2)},
    // gfortran accepts COMPLEX arguments for these (Fortran 2008)
    {"SQRT", generic(IR::SAME, FLOAT)}, {"EXP", generic(IR::SAME, FLOAT)},
    {"LOG", generic(IR::SAME, FLOAT)}, {"SIN", generic(IR::SAME, FLOAT)},
    {"COS", generic(IR::SAME, FLOAT)}, {"TAN", generic(IR::SAME, FLOAT)},
    {"ASIN", generic(IR::SAME, FLOAT)}, {"ACOS", generic(IR::SAME, FLOAT)},
    {"ATAN", generic(IR::SAME, FLOAT, 1, 2)},
    {"SINH", generic(IR::SAME, FLOAT)}, {"COSH", generic(IR::SAME, FLOAT)},
    {"TANH", generic(IR::SAME, FLOAT)},
    {"CONJG", generic(IR::SAME, CPLX)},
    {"REAL", generic(IR::PART, NUMERIC, 1, 2, 1)},
    {"AIMAG", generic(IR::PART, CPLX)},
  };
  return table;
}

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

s::optional<s::reference_wrapper<const IntrinsicInfo>> find_intrinsic(
    s::string_view name)
{
  const umap<s::string, IntrinsicInfo>& table = intrinsic_table();
  auto it = table.find(SymbolTable::key(name));
  if (it == table.end()) return s::nullopt;
  return s::cref(it->second);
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
