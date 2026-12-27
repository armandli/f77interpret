#ifndef F77INTERPRET_PARSER_CONSTANT_ARRAY_H
#define F77INTERPRET_PARSER_CONSTANT_ARRAY_H

#include <cstddef>
#include <cstdint>

#include <vector>

#include <alias.h>
#include <fun_type.h>

namespace f77i {

// The value of a constant array expression, or that of a PARAMETER that is an
// array (ADR-064). The PARAMETER's node and the compiled program share it.
struct ConstantArray {
  struct Dim {
    s::int64_t lower;
    s::int64_t upper;       // lower - 1 if there are no elements along it
  };

  s::vector<Dim> dims;      // none for a scalar, which has one element
  s::vector<char> bytes;    // of the elements in column-major order, as
                            // variables have them
  s::size_t count = 0;      // elements
  FunType type;             // of an element
};

} // namespace f77i

#endif // F77INTERPRET_PARSER_CONSTANT_ARRAY_H
