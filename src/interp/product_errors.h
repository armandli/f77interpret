#ifndef F77INTERPRET_INTERP_PRODUCT_ERRORS_H
#define F77INTERPRET_INTERP_PRODUCT_ERRORS_H

#include <cstdint>

#include <string>
#include <string_view>

#include <alias.h>
#include <intrinsics.h>

namespace f77i {

// What is wrong with the arguments of an intrinsic function whose value is an
// array: the compiler says so if constants tell, else the VM.

inline s::string no_dimension(IF f, s::int64_t dim) {
  return (f == IF::SPREAD ? "the value of " : "the array argument of ") +
         s::string(function_name(f)) + " has no dimension " +
         s::to_string(dim);
}

// m columns of MATRIX_A, n rows of MATRIX_B
inline s::string factor_mismatch(s::uint64_t m, s::uint64_t n) {
  return "the last dimension of argument 1 of MATMUL has " + s::to_string(m) +
         " elements, the first one of argument 2 has " + s::to_string(n);
}

// Dimension dim, from 1, of the argument what has n elements, not m.
inline s::string line_mismatch(
    IF f,
    s::string_view what,
    s::size_t dim,
    s::uint64_t n,
    s::uint64_t m)
{
  return "dimension " + s::to_string(dim) + " of " + s::string(what) + " of " +
         s::string(function_name(f)) + " has " + s::to_string(n) +
         " elements, not " + s::to_string(m);
}

inline s::string too_few_elements(IF f, s::uint64_t n, s::uint64_t needed) {
  return "VECTOR of " + s::string(function_name(f)) + " has " +
         s::to_string(n) + " elements, MASK selects " + s::to_string(needed);
}

} // namespace f77i

#endif // F77INTERPRET_INTERP_PRODUCT_ERRORS_H
