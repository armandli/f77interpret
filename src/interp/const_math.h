#ifndef F77INTERPRET_INTERP_CONST_MATH_H
#define F77INTERPRET_INTERP_CONST_MATH_H

#include <optional>
#include <span>

#include <alias.h>
#include <const_fold.h>
#include <fun_type.h>
#include <intrinsics.h>

namespace f77i {

// The value of the function f of constants of type type where the native's may
// differ from the one gfortran folds (ADR-050): of an elementary function
// from about 100 bits, rounded once to type or, for ABS of a COMPLEX value, to
// its parts' kind; of an INTEGER one, and of FLOOR, CEILING and NINT, exact.
// nullopt for others, and where 100 bits are not enough: a huge angle, a
// result that is not finite.
s::optional<Constant> fold_intrinsic(
    IF f,
    FunType type,
    s::span<const Constant> x);

} // namespace f77i

#endif // F77INTERPRET_INTERP_CONST_MATH_H
