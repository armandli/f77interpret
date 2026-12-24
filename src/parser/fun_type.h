#ifndef F77INTERPRET_PARSER_FUN_TYPE_H
#define F77INTERPRET_PARSER_FUN_TYPE_H

#include <cstddef>

#include <alias.h>

namespace f77i {

// INTEGER < REAL < DOUBLE < COMPLEX is the F77 arithmetic promotion order;
// the parser relies on the numeric values of these four.
enum class TY : int {
  INTEGER = 0, REAL, DOUBLE, COMPLEX, CHARACTER, LOGICAL, VOID, UNKNOWN
};

enum class VT : int {
  VARLEN, UNKNOWN
};

// Storage size in bytes of a type's default kind; for CHARACTER the default
// length 1. 0 for VOID and UNKNOWN.
constexpr size_t default_size(TY type) {
  switch (type) {
  case TY::INTEGER: case TY::REAL: case TY::LOGICAL:
    return 4;

  case TY::DOUBLE: case TY::COMPLEX:
    return 8;

  case TY::CHARACTER:
    return 1;

  default:
    return 0;
  }
}

// size is the CHARACTER length, or the byte size of a numeric or LOGICAL
// kind: INTEGER is INTEGER*4 (size 4), LOGICAL*1 has size 1. varlen marks
// CHARACTER*(*).
struct FunType {
  size_t size;
  TY type;
  bool varlen;

  constexpr explicit FunType(TY type, VT vt = VT::UNKNOWN)
    : size(vt == VT::VARLEN ? 0 : default_size(type)),
      type(type),
      varlen(vt == VT::VARLEN) {}
  constexpr FunType(TY type, size_t size)
    : size(size), type(type), varlen(false) {}
};

} // namespace f77i

#endif // F77INTERPRET_PARSER_FUN_TYPE_H
