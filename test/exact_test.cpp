#include <cstdint>

#include <array>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <arith.h>
#include <exact.h>

// What computes an INTEGER in a constant expression must not wrap around
// (ADR-062): every opcode and native is either checked by exceeded_size or
// named here as one that cannot. A new one fails until somebody has decided.

namespace f77i {

namespace {

constexpr Op OPS[] = {
#define F77I_OP(name, operands, pops, pushes) Op::name,
    F77I_OPS
#undef F77I_OP
};

// The value of the smallest INTEGER of size bytes, and of the largest.
s::int64_t least(s::size_t size) { return INT64_MIN >> (64 - 8 * size); }
s::int64_t most(s::size_t size) { return ~least(size); }

// Whether some of the operands make a result that does not fit.
bool is_checked(Op op) {
  const Slot values[] = {
      to_slot(s::int64_t{INT64_MIN}), to_slot(s::int64_t{INT64_MAX}),
      to_slot(s::int64_t{INT32_MIN}), to_slot(s::int64_t{INT32_MAX}),
      to_slot(s::int64_t{-1}), to_slot(s::int64_t{2}), to_slot(1e30F),
      to_slot(1e30)};
  for (Slot a : values)
    for (Slot b : values) {
      Slot stack[] = {a, b};
      if (exceeded_size(op, stack + 2) != 0) return true;
    }
  return false;
}

bool is_checked(const Native& native) {
  s::size_t size = native.type.size;
  bool real = native.type.type == TY::REAL;
  if (native.type.type != TY::INTEGER or size == 0) size = 8;
  for (s::int64_t a : {least(size), most(size)})
    for (s::int64_t b : {least(size), most(size)}) {
      // two elements each, or the values themselves
      s::array<unsigned char, 16> elements{};
      store_int(elements.data(), size, a);
      store_int(elements.data() + size, size, b);
      auto address = static_cast<Slot>(
          reinterpret_cast<s::uintptr_t>(elements.data()));
      Slot arrays[] = {address, 2, address, 2, 0, 0};
      Slot scalars[] = {real ? to_slot(1e30F)
                        : native.type.type == TY::DOUBLE ? to_slot(1e30)
                                                         : to_slot(a),
                        to_slot(b), 0, 0, 0, 0};
      bool array = native.function == IF::SUM or
                   native.function == IF::PRODUCT or
                   native.function == IF::DOT_PRODUCT;
      if (exceeded_size(native, array ? arrays : scalars) != 0) return true;
    }
  return false;
}

} // namespace

TEST(Exact, OpcodesThatWrapAroundAreChecked) {
  const std::set<Op> checked = {
      Op::ADD_I4, Op::SUB_I4, Op::MUL_I4, Op::ADD_I, Op::SUB_I, Op::MUL_I,
      Op::DIV_I, Op::POW_I, Op::NEG_I, Op::ABS_I4, Op::SEXT_1, Op::SEXT_2,
      Op::SEXT_4, Op::R4_TO_I4, Op::R4_TO_I8, Op::R8_TO_I4, Op::R8_TO_I8,
  };
  const std::set<Op> others = {
      // what is there already, addresses and descriptions of arguments
      Op::CONST_I, Op::CONST_L, Op::CONST_R4, Op::CONST_R8, Op::CONST_C8,
      Op::CONST_S, Op::LOAD_I1, Op::LOAD_I2, Op::LOAD_I4, Op::LOAD_R4,
      Op::LOAD_8, Op::LOAD_16, Op::LOADA_I1, Op::LOADA_I2, Op::LOADA_I4,
      Op::LOADA_R4, Op::LOADA_8, Op::LOADA_16, Op::LOADX_I1, Op::LOADX_I2,
      Op::LOADX_I4, Op::LOADX_R4, Op::LOADX_8, Op::LOADX_16, Op::ELEM1,
      Op::ELEM2, Op::ELEM, Op::REF_S, Op::REFX_S, Op::REFA_S, Op::REFAX_S,
      Op::REF_TEXT, Op::SUBSTR, Op::CONCAT, Op::FIT_S, Op::HANDLER,
      Op::ARRAY_DATA, Op::ARG_CELL, Op::ARG_REF, Op::ARG_ELEM,
      Op::ARG_SUBSTR, Op::ARG_TEXT, Op::ARG_COPY, Op::ARG_UNIT,
      Op::RESULT_S, Op::RESULT_X, Op::RETURN_INDEX,
      // INTEGERs from others, not larger; sizes in 64 bits
      Op::MOD_I, Op::MAX_I, Op::MIN_I, Op::AND_I, Op::OR_I, Op::XOR_I,
      Op::BOUND, Op::LENGTH, Op::COMPARE_S,
      // REAL, COMPLEX and LOGICAL
      Op::ADD_R4, Op::SUB_R4, Op::MUL_R4, Op::DIV_R4, Op::POW_R4, Op::NEG_R4,
      Op::ADD_R8, Op::SUB_R8, Op::MUL_R8, Op::DIV_R8, Op::POW_R8, Op::NEG_R8,
      Op::ADD_C8, Op::SUB_C8, Op::MUL_C8, Op::DIV_C8, Op::POW_C8, Op::NEG_C8,
      Op::ADD_C16, Op::SUB_C16, Op::MUL_C16, Op::DIV_C16, Op::POW_C16,
      Op::NEG_C16, Op::POWI_R4, Op::POWI_R8, Op::POWI_C8, Op::POWI_C16,
      Op::ABS_R4, Op::ABS_R8, Op::SQRT_R4, Op::SQRT_R8, Op::MAX_R4,
      Op::MIN_R4, Op::MAX_R8, Op::MIN_R8, Op::I_TO_L, Op::I_TO_R4,
      Op::I_TO_R8, Op::R4_TO_R8, Op::R8_TO_R4, Op::R4_TO_C8, Op::C8_TO_R4,
      Op::C8_TO_C16, Op::C16_TO_C8, Op::C16_TO_R8, Op::EQ_I, Op::NE_I,
      Op::LT_I, Op::LE_I, Op::GT_I, Op::GE_I, Op::EQ_R4, Op::NE_R4,
      Op::LT_R4, Op::LE_R4, Op::GT_R4, Op::GE_R4, Op::EQ_R8, Op::NE_R8,
      Op::LT_R8, Op::LE_R8, Op::GT_R8, Op::GE_R8, Op::EQ_C8, Op::NE_C8,
      Op::EQ_C16, Op::NE_C16, Op::NOT,
      // the function decides: NativesThatWrapAroundAreChecked
      Op::NATIVE,
  };
  for (Op op : OPS) {
    const OpInfo& info = op_info(op);
    EXPECT_EQ(is_checked(op), checked.contains(op)) << info.name;
    if (info.pushes == 0 and op != Op::NATIVE) continue;
    EXPECT_NE(checked.contains(op), others.contains(op))
        << info.name << " leaves a value: if it is an INTEGER that can wrap "
        "around, exceeded_size has to know the opcode, else this list";
  }
}

TEST(Exact, NativesThatWrapAroundAreChecked) {
  const std::set<IF> checked = {
      IF::ABS, IF::SIGN, IF::DIFFERENCE, IF::SUM, IF::PRODUCT,
      IF::DOT_PRODUCT, IF::NINT, IF::FLOOR, IF::CEILING,
  };
  const std::set<IF> others = {
      // constants have DIFFERENCE instead
      IF::DIM,
      // one of the arguments or elements, or smaller
      IF::MAX, IF::MIN, IF::MERGE, IF::MAXVAL, IF::MINVAL, IF::MOD,
      IF::MODULO,
      // bits, which are meant to get lost; constant_fault looks at the counts
      IF::IAND, IF::IOR, IF::IEOR, IF::NOT, IF::MERGE_BITS, IF::ISHFT,
      IF::ISHFTC, IF::ROTATE, IF::SHIFTL, IF::SHIFTR, IF::RSHIFT, IF::IBITS,
      IF::IBSET, IF::IBCLR, IF::MVBITS, IF::DSHIFTL, IF::DSHIFTR, IF::MASKL,
      IF::MASKR, IF::IALL, IF::IANY, IF::IPARITY, IF::TRANSFER,
      // small numbers, counts and positions in 64 bits
      IF::POPCNT, IF::POPPAR, IF::LEADZ, IF::TRAILZ, IF::EXPONENT, IF::LEN,
      IF::LEN_TRIM, IF::ICHAR, IF::INDEX, IF::SCAN, IF::VERIFY, IF::COUNT,
      IF::MAXLOC, IF::MINLOC, IF::FINDLOC, IF::SELECTED_INT_KIND,
      IF::SELECTED_REAL_KIND, IF::SELECTED_CHAR_KIND,
      IF::SELECTED_LOGICAL_KIND,
      // not in constants: Compiler::visit_intrinsic calls need_value
      IF::LOC, IF::IRAND, IF::TIME, IF::MCLOCK, IF::SYSTEM_CLOCK, IF::ACCESS,
      IF::ALARM, IF::ARGUMENT_COUNT, IF::CHDIR, IF::CHMOD, IF::FGET,
      IF::FGETC, IF::FNUM, IF::FPUT, IF::FPUTC, IF::FSEEK, IF::FSTAT,
      IF::FTELL, IF::GETCWD, IF::GETGID, IF::GETPID, IF::GETUID, IF::HOSTNM,
      IF::IERRNO, IF::KILL, IF::LINK, IF::LSTAT, IF::MALLOC, IF::RENAME,
      IF::SIGNAL, IF::STAT, IF::SYMLNK, IF::SYSTEM, IF::UMASK, IF::UNLINK,
  };
  for (const Native& native : natives()) {
    FunType result = native.result;
    if (result.type == TY::UNKNOWN) result = native.type;
    if (result.type != TY::INTEGER or native.pushes == 0) continue;
    // of COMPLEX and the like only the others are INTEGER
    EXPECT_EQ(is_checked(native), checked.contains(native.function))
        << native_name(native);
    EXPECT_NE(checked.contains(native.function),
              others.contains(native.function))
        << native_name(native) << " has an INTEGER value: if it can wrap "
        "around, exceeded_size has to know the function, else this list";
  }
}

// If exceeded_size lets a value pass, the native computes just that one.
TEST(Exact, WhatPassesIsRight) {
  struct NoEnv final : NativeEnv {
    char* native_text(s::size_t) override { return nullptr; }
    [[noreturn]] void native_error(s::string_view) override { throw 0; }
    s::string native_calls() override { return {}; }
  } env;
  const FunType byte(TY::INTEGER, 1);
  auto expect = [&](IF f, s::array<Slot, 4> slots, int wanted) {
    const Native& native = natives()[*find_native(f, byte, byte)];
    bool fits = wanted >= INT8_MIN and wanted <= INT8_MAX;
    ASSERT_EQ(exceeded_size(native, slots.data()), fits ? 0U : 1U)
        << native_name(native) << " " << wanted;
    if (not fits) return;
    native.call(env, slots.data());
    ASSERT_EQ(slot_int(slots[0]), wanted) << native_name(native);
  };
  for (int a = INT8_MIN; a <= INT8_MAX; ++a)
    for (int b = INT8_MIN; b <= INT8_MAX; ++b) {
      Slot x = to_slot(s::int64_t{a});
      Slot y = to_slot(s::int64_t{b});
      s::int8_t both[] = {static_cast<s::int8_t>(a),
                          static_cast<s::int8_t>(b)};
      auto address = static_cast<Slot>(reinterpret_cast<s::uintptr_t>(both));
      int size = a < 0 ? -a : a;
      expect(IF::ABS, {x}, size);
      expect(IF::SIGN, {x, y}, b < 0 ? -size : size);
      expect(IF::DIFFERENCE, {x, y}, a > b ? a - b : 0);
      expect(IF::SUM, {address, 2}, a + b);
      expect(IF::PRODUCT, {address, 2}, a * b);
      expect(IF::DOT_PRODUCT, {address, 2, address, 2}, a * a + b * b);
    }
}

// Sums that leave the range of Int128 on the way, or for good.
TEST(Exact, Sums) {
  Int128 large = Int128{1} << 126;
  ExactSum sum;
  for (int i = 0; i < 4; ++i)
    sum.add(large);
  EXPECT_FALSE(fits_integer(sum.value(), 8));
  for (int i = 0; i < 8; ++i)
    sum.add(-large);
  EXPECT_FALSE(fits_integer(sum.value(), 8));
  for (int i = 0; i < 4; ++i)
    sum.add(large);
  EXPECT_TRUE(sum.value() == 0);
  sum.add(-3);
  EXPECT_TRUE(sum.value() == -3);
}

} // namespace f77i
