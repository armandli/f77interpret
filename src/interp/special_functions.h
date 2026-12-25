#ifndef F77INTERPRET_INTERP_SPECIAL_FUNCTIONS_H
#define F77INTERPRET_INTERP_SPECIAL_FUNCTIONS_H

#include <cstdint>

#include <alias.h>

namespace f77i {

// Functions of REAL values that the C library lacks (ADR-058).

// ERFC_SCALED: exp(x**2) * erfc(x)
float scaled_erfc(float x);
double scaled_erfc(double x);

// SINPI, ...: angles in half turns, reduced without an error. The values for
// REAL*4 are these, rounded.
double sine_pi(double x);
double cosine_pi(double x);
double tangent_pi(double x);
// an angle in radians in half turns
double half_turns(double angle);

// OUT_OF_RANGE: whether x, truncated or rounded, is no value of an INTEGER
// of size bytes, or no finite one of a REAL of -size bytes
bool is_out_of_range(double x, s::int64_t size, bool rounded);
bool is_out_of_range(s::int64_t x, s::int64_t size, bool rounded);

} // namespace f77i

#endif // F77INTERPRET_INTERP_SPECIAL_FUNCTIONS_H
