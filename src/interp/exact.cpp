#include <exact.h>

#include <climits>
#include <cmath>
#include <cstdint>

#include <algorithm>

#include <arith.h>

namespace f77i {

namespace {

// past every INTEGER kind
constexpr Int128 TOO_LARGE = Int128{1} << 64;

Int128 magnitude(Int128 value) { return value < 0 ? -value : value; }

// Two values of INTEGER kinds; TOO_LARGE stays so.
Int128 product(Int128 a, Int128 b) {
  if (a == 0 or b == 0) return 0;
  if (magnitude(a) >= TOO_LARGE or magnitude(b) >= TOO_LARGE or
      magnitude(a) > (TOO_LARGE - 1) / magnitude(b))
    return TOO_LARGE;
  return a * b;
}

Int128 power(Int128 base, s::int64_t n) {
  if (base == 0 or base == 1 or n < 0) return 0;
  if (base == -1) return n % 2 == 0 ? 1 : -1;
  Int128 result = 1;
  // ends as soon as it is too large
  for (; n > 0 and result != TOO_LARGE; --n)
    result = product(result, base);
  return result;
}

Int128 element(
    const Slot* args,
    s::size_t array,
    s::int64_t i,
    s::size_t size)
{
  return load_int(bytes_at(args[array]) + i * static_cast<s::int64_t>(size),
                  size);
}

Int128 sum(const Slot* args, s::size_t size) {
  Int128 result = 0;
  for (s::int64_t i = 0; i < slot_int(args[1]); ++i)
    result += element(args, 0, i, size);
  return result;
}

Int128 product_of_all(const Slot* args, s::size_t size) {
  Int128 result = 1;
  // a later 0 makes up for what is too large
  for (s::int64_t i = 0; i < slot_int(args[1]); ++i)
    result = product(result, element(args, 0, i, size));
  return result;
}

Int128 dot_product(const Slot* args, s::size_t size) {
  ExactSum result;
  for (s::int64_t i = 0; i < slot_int(args[1]); ++i)
    result.add(element(args, 0, i, size) * element(args, 2, i, size));
  return result.value();
}

s::size_t check(Int128 value, s::size_t size) {
  return fits_integer(value, size) ? 0 : size;
}

s::size_t check_real(double value, s::size_t size) {
  return fits_truncated(value, size) ? 0 : size;
}

// Whether the function counts bits, or names one, that size bytes lack; as
// the parser checks it in constants without arrays.
bool lacks_bits(const Native& native, const Slot* args) {
  auto bits = static_cast<s::int64_t>(8 * native.type.size);
  // ABS and others have no second one
  auto second = [args] { return slot_int(args[1]); };
  auto within = [](s::int64_t value, s::int64_t low, s::int64_t high) {
    return value >= low and value <= high;
  };
  switch (native.function) {
  case IF::BTEST: case IF::IBSET: case IF::IBCLR:
    return not within(second(), 0, bits - 1);

  case IF::ISHFT: case IF::ROTATE:
    return not within(second(), -bits, bits);

  case IF::SHIFTL: case IF::SHIFTR: case IF::RSHIFT:
    return not within(second(), 0, bits);

  case IF::DSHIFTL: case IF::DSHIFTR:
    return not within(slot_int(args[2]), 0, bits);

  case IF::IBITS: {
    s::int64_t size = slot_int(args[2]);
    return not within(size, 0, bits) or not within(second(), 0, bits - size);
  }

  case IF::ISHFTC: {
    s::int64_t size = slot_int(args[2]);
    return not within(size, 1, bits) or not within(second(), -size, size);
  }

  case IF::MASKL: case IF::MASKR:
    return not within(slot_int(args[0]), 0,
                      static_cast<s::int64_t>(8 * native.result.size));

  default:
    return false;
  }
}

} // namespace

bool fits_integer(Int128 value, s::size_t size) {
  Int128 limit = Int128{1} << (8 * size - 1);
  return value >= -limit and value < limit;
}

bool fits_truncated(double value, s::size_t size) {
  double limit = s::ldexp(1.0, static_cast<int>(8 * size - 1));
  value = s::trunc(value);
  return value >= -limit and value < limit;
}

s::string range_error(s::size_t size) {
  return "constant expression exceeds the range of INTEGER*" +
         s::to_string(size);
}

s::size_t exceeded_size(Op op, const Slot* top) {
  auto last = [top](s::size_t i) { return Int128{slot_int(*(top - i))}; };
  switch (op) {
  case Op::ADD_I4: return check(last(2) + last(1), 4);
  case Op::SUB_I4: return check(last(2) - last(1), 4);
  case Op::MUL_I4: return check(last(2) * last(1), 4);
  case Op::ADD_I:  return check(last(2) + last(1), 8);
  case Op::SUB_I:  return check(last(2) - last(1), 8);
  case Op::MUL_I:  return check(last(2) * last(1), 8);
  // the VM reports a division by zero
  case Op::DIV_I:
    return last(1) == 0 ? 0 : check(last(2) / last(1), 8);
  case Op::POW_I:
    return check(power(last(2), slot_int(top[-1])), 8);
  case Op::NEG_I:  return check(-last(1), 8);
  case Op::ABS_I4: return check(magnitude(last(1)), 4);
  case Op::SEXT_1: return check(last(1), 1);
  case Op::SEXT_2: return check(last(1), 2);
  case Op::SEXT_4: return check(last(1), 4);
  case Op::R4_TO_I4: return check_real(double{slot_r4(top[-1])}, 4);
  case Op::R4_TO_I8: return check_real(double{slot_r4(top[-1])}, 8);
  case Op::R8_TO_I4: return check_real(slot_r8(top[-1]), 4);
  case Op::R8_TO_I8: return check_real(slot_r8(top[-1]), 8);
  default:         return 0;
  }
}

s::size_t exceeded_size(const Native& native, const Slot* args) {
  // the function of a REAL that native takes, computed in REAL*8
  auto real = [&](double (*function)(double)) {
    double x = native.type.type == TY::REAL ? double{slot_r4(args[0])}
                                            : slot_r8(args[0]);
    return check_real(function(x), native.result.size);
  };
  switch (native.function) {
  case IF::NINT:    return real(s::round);
  case IF::FLOOR:   return real(s::floor);
  case IF::CEILING: return real(s::ceil);
  default:          break;
  }
  s::size_t size = native.type.size;
  if (native.type.type != TY::INTEGER or size == 0) return 0;
  switch (native.function) {
  case IF::ABS:
    return check(magnitude(slot_int(args[0])), size);

  case IF::SIGN: {
    Int128 value = magnitude(slot_int(args[0]));
    return check(slot_int(args[1]) < 0 ? -value : value, size);
  }

  case IF::DIFFERENCE:
    return check(s::max(Int128{slot_int(args[0])} - slot_int(args[1]),
                        Int128{0}), size);

  case IF::SUM:         return check(sum(args, size), size);
  case IF::PRODUCT:     return check(product_of_all(args, size), size);
  // the native reports counts that differ
  case IF::DOT_PRODUCT:
    return args[1] != args[3] ? 0 : check(dot_product(args, size), size);
  default:              return 0;
  }
}

s::string constant_fault(const Native& native, const Slot* args) {
  if (s::size_t size = exceeded_size(native, args); size != 0)
    return range_error(size);
  if (native.function == IF::CHAR and args[0] > UCHAR_MAX)
    return "there is no character " + s::to_string(slot_int(args[0]));
  if (lacks_bits(native, args))
    return "bit position or count of " + s::string(
        function_name(native.function)) + " is out of range";
  return {};
}

} // namespace f77i
