#ifndef F77INTERPRET_PARSER_TYPING_H
#define F77INTERPRET_PARSER_TYPING_H

#include <cstddef>
#include <cstdint>

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include <alias.h>
#include <fun_type.h>

namespace f77i {

// Static F77 typing rules as gfortran -std=legacy applies them (ADR-016,
// ADR-024). An operator's result is TY::UNKNOWN when an operand's type is
// UNKNOWN or does not fit, which the parser reports.

bool is_numeric(TY type);
// An assignment converts the value to the target's type: gfortran
// -std=legacy converts between all numeric types and between INTEGER and
// LOGICAL, CHARACTER only to CHARACTER.
bool assignable(TY to, TY from);

// INTEGER, DOUBLE PRECISION, ...; "type" for VOID and UNKNOWN
const char* type_keyword(TY type);
// a type as F77 source spells it: INTEGER*2, CHARACTER*(*), REAL (a
// default kind has no suffix)
s::string type_text(FunType type);
// INTEGER < REAL < DOUBLE < COMPLEX keeping kinds.
FunType arith_type(FunType left, FunType right);
// .AND. .OR. .EQV. .NEQV. .NOT.
FunType logical_type(FunType left, FunType right);
FunType concat_type(FunType left, FunType right);
// unary + and -
FunType sign_type(FunType operand);
// numeric or LOGICAL type*len for the kinds gfortran supports, else nullopt
s::optional<FunType> sized_type(TY type, s::size_t len);
// REAL of byte size size: REAL*8 is DOUBLE PRECISION
FunType real_of_size(s::size_t size);
// what gfortran makes the addresses of a type multiples of: its size, for
// COMPLEX that of a part, for CHARACTER 1; 8 for UNKNOWN
s::size_t storage_alignment(FunType type);

// How an intrinsic's result type follows from its arguments.
enum class IR : int {
  FIXED,  // FunType fixed, whatever the arguments
  SAME,   // the arguments' common type, keeping the largest kind
  ABS,    // as SAME, but COMPLEX*n gives REAL*(n/2)
  PART,   // REAL, AIMAG: COMPLEX*n gives REAL*(n/2), others default REAL
  FIRST,  // the first argument's type (HUGE, ISHFT, ADJUSTL)
  LAST,   // the last argument's type (BESJN)
  PROMOTE,  // fixed promoted with the arguments' types (COMPLEX)
  MATRIX,   // as PROMOTE, but LOGICAL of LOGICAL ones of any kind (MATMUL)
  OTHER,  // not typed: UNKNOWN (TRANSFER)
};

// Most dimensions of an array: gfortran's limit (F77 allows 7).
constexpr s::size_t MAX_RANK = 15;

// No upper bound on the argument count (MAX, MIN and their specific names).
constexpr s::uint8_t MANY_ARGS = UINT8_MAX;

// What the bare name of a procedure is as an argument (SIN(F)): nothing
// special, a value (an error for a procedure), a value unless it is only
// EXTERNAL, with no type and never referenced (INT(F)), or the procedure
// itself (CALL S(F), LOC(F)).
enum class BareArg : s::uint8_t { NONE, VALUE, EXTERNAL, PROCEDURE };

struct IntrinsicInfo {
  FunType fixed;
  IR rule;
  // bit per TY the typed arguments may have; the second and the third
  // argument have their own domain when it is not 0 (SCALE(X, I))
  s::uint8_t domain;
  s::uint8_t domain2;
  s::uint8_t domain3;
  // argument counts gfortran accepts, a KIND argument included
  // (INT(A, KIND), CMPLX(X, Y, KIND))
  s::uint8_t min_args;
  s::uint8_t max_args;
  // position of the KIND argument (INT(A, KIND): 1), 0 for none; it gives
  // the kind of the fixed type, or of REAL for REAL, AINT and ANINT
  s::uint8_t kind_index;
  // byte size every typed argument must have, 0 for any kind: the
  // specific names take one kind (IABS INTEGER*4, DSQRT REAL*8)
  s::uint8_t arg_size;
  // leading arguments whose types are checked: INDEX(S, T, BACK) checks
  // the two strings
  s::uint8_t checked;
  // leading arguments with one type and kind (SIGN, ATAN2: 2), 0 for none
  s::uint8_t same_kind;
  BareArg bare_arg;
  // may be passed as an actual argument (SIN; not MAX, DERF)
  bool passable : 1;
  // a type statement for the name (REAL*8 RAND) may change the type of a
  // reference in gfortran, which ignores it for most names
  bool declarable : 1;
  // the first argument is an array (SIZE, SUM)
  bool array : 1;
  // a reference whose arguments are constant is a constant (IAND, not RAND)
  bool constant : 1;
  // the value does not depend on the arguments' values (KIND, LEN, SIZE): an
  // array bound may inquire about any variable
  bool inquiry : 1;
  // an inquiry about the argument's type only, always a constant (HUGE)
  bool model : 1;
};
static_assert(sizeof(IntrinsicInfo) <= 32);

// The F77 intrinsic functions (table 5) and the double complex extensions
// DCMPLX, DCONJG, DIMAG and DREAL, looked up case-insensitively.
s::optional<s::reference_wrapper<const IntrinsicInfo>> find_intrinsic(
    s::string_view name);
// A function gfortran knows beyond the F77 table (MIL-STD-1753 IAND,
// ISHFT, BTEST; DFLOAT, CDABS, HUGE, LEN_TRIM, SCAN, SIND, NORM2, ...; 233
// names, binary search), with its result type, argument counts and types.
s::optional<s::reference_wrapper<const IntrinsicInfo>> find_gnu_intrinsic(
    s::string_view name);

// How an intrinsic subroutine uses an argument.
enum class DU : s::uint8_t {
  VALUE,    // any expression
  VARIABLE, // a variable that the subroutine reads or writes in place
  INPUT,    // an array that it only reads: any expression
  RESULT,   // a variable that gets the value the function of this name has, or
            // would have (STATUS of CHDIR)
};

// A dummy argument of an intrinsic subroutine (ADR-058).
struct DummyInfo {
  s::string_view name;          // its keyword
  s::uint8_t domain;            // bit per TY
  // the kinds it takes: the sum of their bytes, 0 for all
  s::uint8_t kinds;
  // least number of elements of an array, which must be a whole one with one
  // dimension; 0 for a scalar
  s::uint8_t elements;
  DU use;
  bool optional;
  bool any_shape;               // a scalar or a whole array (HARVEST)
  s::int8_t missing;            // the value of an omitted VALUE

  bool accepts(FunType type) const;
};

struct SubroutineInfo {
  static constexpr s::size_t MAX_DUMMIES = 5;

  s::span<const DummyInfo> arguments() const {
    s::size_t count = 0;
    while (count < MAX_DUMMIES and not dummies[count].name.empty())
      ++count;
    return {dummies, count};
  }

  s::string_view name;
  DummyInfo dummies[MAX_DUMMIES];
};

// Whether the value of the intrinsic function depends on the bounds of its
// argument: SIZE, LBOUND, UBOUND and SIZEOF.
bool is_shape_inquiry(s::string_view name);
// The dummy arguments of a function of a whole array (SUM, MAXLOC, SIZE,
// MATMUL, RESHAPE, ...), which have keywords; empty for others.
s::span<const DummyInfo> array_dummies(s::string_view name);
// The place of the argument keyword of a function that is none of an array and
// takes a fixed number of them: 1 for MOD and P.
s::optional<s::size_t> argument_place(
    s::string_view name,
    s::string_view keyword);
// A subroutine gfortran knows that a FORTRAN 77 program can call (EXIT,
// GETARG, ETIME, RANDOM_SEED, ...).
s::optional<s::reference_wrapper<const SubroutineInfo>>
find_intrinsic_subroutine(s::string_view name);
// The same with those that no such program can call, because their arguments
// must be ALLOCATABLE or coarrays (74 names probed with CALL).
bool is_gnu_intrinsic_subroutine(s::string_view name);
// "REAL", "INTEGER*4", ...: what the argument may be
s::string dummy_text(const DummyInfo& dummy);
// argument i (from 0) of count typed ones may be of type type
bool intrinsic_accepts(
    const IntrinsicInfo& info,
    FunType type,
    s::size_t i,
    s::size_t count);
// argument i may be of any type, a Hollerith constant included (KIND)
bool accepts_any(const IntrinsicInfo& info, s::size_t i, s::size_t count);
// the types argument i may have: "REAL or COMPLEX", "INTEGER*4", ...
s::string intrinsic_domain_text(
    const IntrinsicInfo& info,
    s::size_t i,
    s::size_t count);
// false when two known numeric arguments of a SAME/ABS intrinsic differ in
// type (INTEGER, REAL/DOUBLE, COMPLEX): gfortran rejects MAX(1, 2.0)
bool same_type_args(const IntrinsicInfo& info, s::span<const FunType> args);
FunType intrinsic_result(
    const IntrinsicInfo& info,
    s::span<const FunType> args);

// HUGE, TINY and EPSILON of a REAL or DOUBLE PRECISION argument; nullopt for
// another name (a key) or type.
s::optional<double> model_value(s::string_view name, FunType type);
// BIT_SIZE, DIGITS, HUGE, RADIX, RANGE, PRECISION, MAXEXPONENT and
// MINEXPONENT of an argument of type.
s::optional<long long> model_number(s::string_view name, FunType type);

} // namespace f77i

#endif // F77INTERPRET_PARSER_TYPING_H
