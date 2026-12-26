#ifndef F77INTERPRET_INTERP_EXACT_H
#define F77INTERPRET_INTERP_EXACT_H

#include <cstddef>
#include <cstdint>

#include <string>

#include <alias.h>
#include <chunk.h>
#include <const_fold.h>
#include <intrinsics.h>

namespace f77i {

// INTEGER arithmetic in constant expressions that the VM computes: at run
// time it wraps around, in a constant that is an error (ADR-062).

// A sum of products of any INTEGERs, which can pass the range of Int128.
struct ExactSum {
  void add(Int128 product) {
    mLow += product & UINT64_MAX;
    mHigh += product >> 64;
  }
  // one that no INTEGER kind has if the sum is larger than Int128
  Int128 value() const {
    Int128 high = mHigh + (mLow >> 64);
    if (high < INT64_MIN or high > INT64_MAX) return Int128{1} << 126;
    return high * (Int128{1} << 64) + (mLow & UINT64_MAX);
  }

private:
  Int128 mLow = 0;      // the lower 64 bits of each, not negative
  Int128 mHigh = 0;
};

// Whether an INTEGER of size bytes has the value, or that of a REAL without
// its fraction; no for a NaN.
bool fits_integer(Int128 value, s::size_t size);
bool fits_truncated(double value, s::size_t size);
s::string range_error(s::size_t size);

// The size of the INTEGER kind that the result of the opcode, or of the
// native, is too large for; 0 if it fits. top is past the operands, args at
// the first argument.
s::size_t exceeded_size(Op op, const Slot* top);
s::size_t exceeded_size(const Native& native, const Slot* args);

// What is wrong with the arguments of the native in a constant expression:
// exceeded_size, a character that there is not, a bit that the kind does not
// have; empty if nothing is.
s::string constant_fault(const Native& native, const Slot* args);

} // namespace f77i

#endif // F77INTERPRET_INTERP_EXACT_H
