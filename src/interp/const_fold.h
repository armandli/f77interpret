#ifndef F77INTERPRET_INTERP_CONST_FOLD_H
#define F77INTERPRET_INTERP_CONST_FOLD_H

#include <cstdint>

#include <optional>
#include <string_view>

#include <alias.h>
#include <ast.h>
#include <fun_type.h>

namespace f77i {

__extension__ typedef __int128 Int128;

// The value of a constant expression while it is compiled (ADR-047).
// gfortran evaluates these exactly: INTEGER values do not wrap around
// before the constant is used, REAL and COMPLEX + - * and REAL / are
// correctly rounded; COMPLEX / and ** with an INTEGER exponent are rounded
// from about 100 bits.
struct Constant {
  Int128 integer = 0;       // INTEGER, or LOGICAL as 0 and 1
  double re = 0;            // REAL (a REAL*4 value exactly), COMPLEX
  double im = 0;
  s::uint32_t text = 0;     // CHARACTER: offset and length in Chunk::text
  s::uint32_t length = 0;
};

// The value of a REAL constant's text ("1.5D0", "2._8") rounded to size
// bytes, 4 or 8. Below the smallest denormal number it is 0 (gfortran).
double real_constant(s::string_view text, s::size_t size);

// The value of a digit string, up to a kind suffix; nullopt past 126 bits.
s::optional<Int128> integer_constant(s::string_view text);

// value converted between numeric types of supported kinds, and between
// INTEGER and LOGICAL
Constant convert_constant(const Constant& value, FunType from, FunType to);

// + - * / and ** of operands of type type, or for ** with a REAL or COMPLEX
// base an INTEGER right operand (int_power). nullopt when the operation is
// left to run time: a division by zero, an INTEGER past 128 bits, which
// then wraps around.
s::optional<Constant> fold_arithmetic(
    BOP op,
    FunType type,
    const Constant& left,
    const Constant& right,
    bool int_power);

// a relational operator between numeric operands of type type
bool fold_comparison(
    BOP op,
    FunType type,
    const Constant& left,
    const Constant& right);

// -value
Constant negated(const Constant& value, FunType type);

// The bytes that value, a numeric or LOGICAL one, has in a variable of type.
void append_value(s::string& out, const Constant& value, FunType type);
// The value of type that the bytes at at are.
Constant stored_value(const char* at, FunType type);

} // namespace f77i

#endif // F77INTERPRET_INTERP_CONST_FOLD_H
