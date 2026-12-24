#include <vm.h>

#include <cassert>
#include <cfenv>
#include <cstring>

#include <algorithm>
#include <new>
#include <utility>

#include <arith.h>
#include <disassembler.h>

namespace f77i {

namespace {

// The operands of a run-time operation take the slots below top; the result
// of the instruction replaces the lowest of them.

s::string_view text_at(const Slot* at) {
  return {reinterpret_cast<const char*>(static_cast<s::uintptr_t>(at[0])),
          static_cast<s::size_t>(at[1])};
}

void put_text(Slot* at, const void* data, s::size_t size) {
  at[0] = static_cast<Slot>(reinterpret_cast<s::uintptr_t>(data));
  at[1] = static_cast<Slot>(size);
}

Complex<double> complex_at(const Slot* at) {
  return {slot_r8(at[0]), slot_r8(at[1])};
}

void put_complex(Slot* at, Complex<double> value) {
  at[0] = to_slot(value.re);
  at[1] = to_slot(value.im);
}

// An ordered comparison of a NaN signals, as the one gfortran compiles does
// (the note STOP prints); == and != do not.
template <typename Real>
bool ordered(Real a, Real b, bool result) {
  if (not result and (s::isnan(a) or s::isnan(b))) s::feraiseexcept(FE_INVALID);
  return result;
}

// 0, 1 or 2 for a negative, zero or positive value; a NaN is positive
// (gfortran).
template <typename Real>
s::size_t sign_index(Real v) {
  if (ordered(v, Real(0), v < 0)) return 0;
  return v == 0 ? 1 : 2;
}

// Iterations of a DO loop after the first one.
s::uint64_t iterations(s::int64_t first, s::int64_t last, s::int64_t step) {
  auto from = static_cast<s::uint64_t>(first);
  auto to = static_cast<s::uint64_t>(last);
  auto by = static_cast<s::uint64_t>(step);
  return step > 0 ? (to - from) / by : (from - to) / (0 - by);
}

template <typename Number>
bool no_iterations(Number first, Number last, Number step) {
  return step > 0 ? last < first : last > first;
}

constexpr s::string_view RESUME_HELP =
    "To resume execution, type go.  Other input will terminate the job.\n";

} // namespace

char* VM::TempText::allocate(s::size_t bytes) {
  if (blocks.empty() or bytes > size - used) {
    size = s::max({s::size_t{4096}, bytes, 2 * size});
    used = 0;
    blocks.push_back(s::make_unique_for_overwrite<char[]>(size));
  }
  char* p = blocks.back().get() + used;
  used += bytes;
  return p;
}

VM::VM(
    const Chunk& chunk,
    s::istream& in,
    s::ostream& out,
    s::ostream& err,
    const SourceMap* map,
    VMOptions options)
  : mChunk(chunk),
    mIn(in),
    mErr(err),
    mMap(map),
    mOutput(out, options.flush_records),
    mStorage(),
    mStack(chunk.stack_size + 1),
    mTemps(),
    mTrace(options.trace) {}

int VM::run() {
  s::size_t size = s::max<s::size_t>(mChunk.storage_size, 1);
  mStorage.reset(static_cast<unsigned char*>(s::calloc(size, 1)));
  if (mStorage == nullptr)
    fail(mChunk.code.data(), "cannot allocate the program's storage of " +
         s::to_string(size) + " bytes");
  for (const Variable& v : mChunk.variables)
    if (v.type.type == TY::CHARACTER)
      s::memset(mStorage.get() + v.offset, ' ', v.size);
  s::feclearexcept(FE_ALL_EXCEPT);
  try {
    int status = mTrace ? execute<true>() : execute<false>();
    mOutput.flush();
    return status;
  } catch (const execution_error&) {
    mOutput.abandon();
    mOutput.flush();
    throw;
  }
}

void VM::trace(const s::uint32_t* ip, const Slot* top) const {
  mErr << "          [";
  for (const Slot* p = mStack.data(); p != top; ++p)
    mErr << " " << slot_int(*p);
  mErr << " ]\n";
  Disassembler(mChunk).print_instruction(
      mErr, static_cast<s::size_t>(ip - mChunk.code.data()));
}

// The bodies that contain the GO TO and have an entry for the label are
// nested in each other: the last to begin before it is the innermost.
s::uint32_t VM::label_target(const s::uint32_t* ip, s::int64_t label) const {
  s::uint32_t list = ip[0];
  s::uint32_t position = ip[1];
  auto after = s::upper_bound(
      mChunk.labels.begin(), mChunk.labels.end(), s::pair(label, position),
      [](const s::pair<s::int64_t, s::uint32_t>& at, const LabelTarget& t) {
        return at.first != t.label ? at.first < t.label
                                   : at.second < t.enter;
      });
  bool found = after != mChunk.labels.begin() and
               (after - 1)->label == label and (after - 1)->exit > position;
  if (found and list != Chunk::NO_LIST) {
    const s::vector<int>& labels = mChunk.label_lists[list];
    found = s::binary_search(labels.begin(), labels.end(), label);
  }
  if (not found)
    fail(ip + 1, "the variable of the assigned GO TO holds " +
         s::to_string(label) + ", no label it may branch to");
  return (after - 1)->target;
}

void VM::output_array(const ArrayDesc& array) {
  const unsigned char* p = mStorage.get() + array.base;
  s::size_t size = array.type.size;
  for (s::uint64_t i = 0; i < array.count; ++i, p += size) {
    switch (array.type.type) {
    case TY::INTEGER:
      mOutput.integer(load_int(p, size), size);

    break; case TY::LOGICAL:
      mOutput.logical(load_int(p, size) != 0);

    break; case TY::REAL:
      mOutput.real(load_as<float>(p));

    break; case TY::DOUBLE:
      mOutput.real(load_as<double>(p));

    break; case TY::COMPLEX:
      if (size == 8) mOutput.complex(load_as<Complex<float>>(p));
      else mOutput.complex(load_as<Complex<double>>(p));

    break; default:
      mOutput.text({reinterpret_cast<const char*>(p), size});
    }
  }
}

// STOP: the output, then on the error stream a note on the floating-point
// exceptions so far and the message.
int VM::stop(s::string_view code, int status, bool message) {
  static constexpr struct { int flag; const char* name; } FLAGS[] = {
    {FE_INVALID, "IEEE_INVALID_FLAG"},
    {FE_DIVBYZERO, "IEEE_DIVIDE_BY_ZERO"},
    {FE_OVERFLOW, "IEEE_OVERFLOW_FLAG"},
    {FE_UNDERFLOW, "IEEE_UNDERFLOW_FLAG"},
  };
  s::string note;
  for (const auto& [flag, name] : FLAGS)
    if (s::fetestexcept(flag) != 0) note += s::string(" ") + name;
  mOutput.flush();
  if (not note.empty())
    mErr << "Note: The following floating-point exceptions are signalling:"
         << note << "\n";
  if (message) mErr << "STOP " << code << "\n";
  mErr.flush();
  // the parent process sees the low 8 bits
  return status & 0xFF;
}

// PAUSE: whether the next three characters of input are "go" and a newline,
// as gfortran reads them.
bool VM::resumed(s::string_view code) {
  mOutput.flush();
  mErr << "PAUSE " << code << "\n" << RESUME_HELP << s::flush;
  s::string answer;
  while (answer.size() < 3 and not answer.ends_with('\n')) {
    int c = mIn.get();
    if (c == s::char_traits<char>::eof()) break;
    answer += static_cast<char>(c);
  }
  if (answer != "go\n") return false;
  mErr << "RESUMED\n" << s::flush;
  return true;
}

template <bool TRACE>
int VM::execute() {
  const s::uint32_t* const code = mChunk.code.data();
  const Slot* const constants = mChunk.constants.data();
  unsigned char* const storage = mStorage.get();
  const s::uint32_t* ip = code;
  Slot* top = mStack.data();        // one past the top

  // opcodes with one result from two operands of one slot, or from one
#define F77I_BINARY(name, get, expression)                                    \
  break; case Op::name: {                                                     \
    auto a = get(top[-2]);                                                    \
    auto b = get(top[-1]);                                                    \
    top[-2] = to_slot(expression);                                            \
    --top;                                                                    \
  }
#define F77I_UNARY(name, get, expression)                                     \
  break; case Op::name: {                                                     \
    auto a = get(top[-1]);                                                    \
    top[-1] = to_slot(expression);                                            \
  }
#define F77I_COMPLEX16(name, expression)                                      \
  break; case Op::name: {                                                     \
    Complex<double> a = complex_at(top - 4);                                  \
    Complex<double> b = complex_at(top - 2);                                  \
    put_complex(top - 4, expression);                                         \
    top -= 2;                                                                 \
  }
#define F77I_COMPARE(suffix, get)                                             \
  F77I_BINARY(EQ_##suffix, get, a == b)                                       \
  F77I_BINARY(NE_##suffix, get, a != b)                                       \
  F77I_BINARY(LT_##suffix, get, ordered(a, b, a < b))                         \
  F77I_BINARY(LE_##suffix, get, ordered(a, b, a <= b))                        \
  F77I_BINARY(GT_##suffix, get, ordered(a, b, a > b))                         \
  F77I_BINARY(GE_##suffix, get, ordered(a, b, a >= b))
  // DO and its NEXT for a REAL or DOUBLE PRECISION variable; the count of
  // iterations is the truncated quotient, as gfortran computes it
#define F77I_REAL_LOOP(suffix, Real, get)                                     \
  break; case Op::DO_##suffix: {                                              \
    top -= 3;                                                                 \
    Real first = get(top[0]);                                                 \
    Real last = get(top[1]);                                                  \
    Real step = get(top[2]);                                                  \
    if (step == 0) fail(ip, "the step of a DO loop is zero");                 \
    store_as(storage + ip[0], first);                                         \
    if (no_iterations(first, last, step)) {                                   \
      ip = code + ip[2];                                                      \
      break;                                                                  \
    }                                                                         \
    store_as(storage + ip[1], static_cast<s::uint64_t>(                       \
        to_integer<s::int64_t>((last - first) / step)));                      \
    store_as(storage + ip[1] + 8, step);                                      \
    ip += 3;                                                                  \
  }                                                                           \
  break; case Op::NEXT_##suffix: {                                            \
    unsigned char* cells = storage + ip[1];                                   \
    store_as(storage + ip[0], load_as<Real>(storage + ip[0]) +                \
                                  load_as<Real>(cells + 8));                  \
    auto left = load_as<s::uint64_t>(cells);                                  \
    if (left != 0) store_as(cells, left - 1);                                 \
    ip = left != 0 ? code + ip[2] : ip + 3;                                   \
  }

  while (true) {
    if constexpr (TRACE) trace(ip, top);
    switch (static_cast<Op>(*ip++)) {
    case Op::CONST_I: case Op::CONST_L: case Op::CONST_R4: case Op::CONST_R8:
    case Op::CONST_C8:
      *top++ = constants[*ip++];

    break; case Op::CONST_S:
      put_text(top, mChunk.text.data() + ip[0], ip[1]);
      top += 2;
      ip += 2;

    break; case Op::LOAD_I1:
      *top++ = to_slot(s::int64_t{load_as<s::int8_t>(storage + *ip++)});

    break; case Op::LOAD_I2:
      *top++ = to_slot(s::int64_t{load_as<s::int16_t>(storage + *ip++)});

    break; case Op::LOAD_I4:
      *top++ = to_slot(s::int64_t{load_as<s::int32_t>(storage + *ip++)});

    break; case Op::LOAD_R4:
      *top++ = load_as<s::uint32_t>(storage + *ip++);

    break; case Op::LOAD_8:
      *top++ = load_as<Slot>(storage + *ip++);

    break; case Op::LOAD_16:
      s::memcpy(top, storage + *ip++, 16);
      top += 2;

    break; case Op::STORE_1:
      store_as(storage + *ip++, static_cast<s::uint8_t>(*--top));

    break; case Op::STORE_2:
      store_as(storage + *ip++, static_cast<s::uint16_t>(*--top));

    break; case Op::STORE_4:
      store_as(storage + *ip++, static_cast<s::uint32_t>(*--top));

    break; case Op::STORE_8:
      store_as(storage + *ip++, *--top);

    break; case Op::STORE_16:
      top -= 2;
      s::memcpy(storage + *ip++, top, 16);

    break; case Op::ELEM1: {
      const ArrayDesc& array = mChunk.arrays[*ip++];
      const ArrayDim& d = array.dims[0];
      s::int64_t index = slot_int(top[-1]);
      if (index < d.lower or index > d.upper) bad_index(ip, array, 0, index);
      top[-1] = array.base + static_cast<s::uint64_t>(index - d.lower) *
                                 d.stride;
    }

    break; case Op::ELEM2: {
      const ArrayDesc& array = mChunk.arrays[*ip++];
      const ArrayDim* d = array.dims.data();
      s::int64_t i = slot_int(top[-2]);
      s::int64_t j = slot_int(top[-1]);
      if (i < d[0].lower or i > d[0].upper) bad_index(ip, array, 0, i);
      if (j < d[1].lower or j > d[1].upper) bad_index(ip, array, 1, j);
      --top;
      top[-1] = array.base +
                static_cast<s::uint64_t>(i - d[0].lower) * d[0].stride +
                static_cast<s::uint64_t>(j - d[1].lower) * d[1].stride;
    }

    break; case Op::ELEM: {
      const ArrayDesc& array = mChunk.arrays[*ip++];
      top -= array.dims.size();
      Slot offset = array.base;
      for (s::size_t i = 0; i < array.dims.size(); ++i) {
        const ArrayDim& d = array.dims[i];
        s::int64_t index = slot_int(top[i]);
        if (index < d.lower or index > d.upper)
          bad_index(ip, array, i, index);
        // unsigned: a later dimension may be empty, and then the bounds of
        // this one can be further apart than an INTEGER*8 holds
        offset += (static_cast<s::uint64_t>(index) -
                   static_cast<s::uint64_t>(d.lower)) * d.stride;
      }
      *top++ = offset;
    }

    break; case Op::LOADX_I1:
      top[-1] = to_slot(s::int64_t{load_as<s::int8_t>(storage + top[-1])});

    break; case Op::LOADX_I2:
      top[-1] = to_slot(s::int64_t{load_as<s::int16_t>(storage + top[-1])});

    break; case Op::LOADX_I4:
      top[-1] = to_slot(s::int64_t{load_as<s::int32_t>(storage + top[-1])});

    break; case Op::LOADX_R4:
      top[-1] = load_as<s::uint32_t>(storage + top[-1]);

    break; case Op::LOADX_8:
      top[-1] = load_as<Slot>(storage + top[-1]);

    break; case Op::LOADX_16:
      s::memcpy(top - 1, storage + top[-1], 16);
      ++top;

    break; case Op::STOREX_1:
      top -= 2;
      store_as(storage + top[1], static_cast<s::uint8_t>(top[0]));

    break; case Op::STOREX_2:
      top -= 2;
      store_as(storage + top[1], static_cast<s::uint16_t>(top[0]));

    break; case Op::STOREX_4:
      top -= 2;
      store_as(storage + top[1], static_cast<s::uint32_t>(top[0]));

    break; case Op::STOREX_8:
      top -= 2;
      store_as(storage + top[1], top[0]);

    break; case Op::STOREX_16:
      top -= 3;
      s::memcpy(storage + top[2], top, 16);

    break; case Op::REF_S:
      put_text(top, storage + ip[0], ip[1]);
      top += 2;
      ip += 2;

    break; case Op::REFX_S:
      put_text(top - 1, storage + top[-1], *ip++);
      ++top;

    break; case Op::SUBSTR: {
      s::uint32_t given = *ip++;
      const s::string& name = mChunk.names[*ip++];
      s::int64_t last = (given & SUBSTR_LAST) != 0 ? slot_int(*--top) : -1;
      s::int64_t first = (given & SUBSTR_FIRST) != 0 ? slot_int(*--top) : 1;
      s::string_view text = text_at(top - 2);
      auto length = static_cast<s::int64_t>(text.size());
      if ((given & SUBSTR_LAST) == 0) last = length;
      if (first > last) {
        put_text(top - 2, text.data(), 0);
        break;
      }
      if (first < 1 or last > length)
        fail(ip, "the substring (" + s::to_string(first) + ":" +
             s::to_string(last) + ") of '" + name + "' is outside its " +
             s::to_string(length) + " characters");
      put_text(top - 2, text.data() + (first - 1),
               static_cast<s::size_t>(last - first + 1));
    }

    break; case Op::CONCAT: {
      s::size_t slots = 2 * s::size_t{*ip++};
      top -= slots;
      s::size_t size = 0;
      for (s::size_t i = 0; i < slots; i += 2)
        size += static_cast<s::size_t>(top[i + 1]);
      char* text = nullptr;
      try {
        text = mTemps.allocate(size);
      } catch (const s::bad_alloc&) {
        fail(ip, "no memory for a character value of " + s::to_string(size) +
             " characters");
      }
      char* p = text;
      for (s::size_t i = 0; i < slots; i += 2) {
        s::string_view part = text_at(top + i);
        p = s::copy(part.begin(), part.end(), p);
      }
      put_text(top, text, size);
      top += 2;
    }

    break; case Op::COMPARE_S:
      top -= 4;
      *top = to_slot(s::int64_t{compare_text(text_at(top),
                                             text_at(top + 2))});
      ++top;

    // the value may overlap the variable: C(2:5) = C(1:4)
    break; case Op::STORE_S: {
      top -= 4;
      s::string_view value = text_at(top);
      s::string_view target = text_at(top + 2);
      auto* to = const_cast<char*>(target.data());
      s::size_t size = s::min(value.size(), target.size());
      s::memmove(to, value.data(), size);
      s::memset(to + size, ' ', target.size() - size);
    }

    break; case Op::FREE_TEMPS:
      mTemps.clear();

    F77I_BINARY(ADD_I4, slot_int, wrap_int(a + b, 4))
    F77I_BINARY(SUB_I4, slot_int, wrap_int(a - b, 4))
    F77I_BINARY(MUL_I4, slot_int, wrap_int(a * b, 4))
    F77I_BINARY(ADD_I, slot_int, wrap_add(a, b))
    F77I_BINARY(SUB_I, slot_int, wrap_sub(a, b))
    F77I_BINARY(MUL_I, slot_int, wrap_mul(a, b))

    break; case Op::DIV_I: {
      --top;
      if (top[0] == 0) fail(ip, "integer division by zero");
      top[-1] = to_slot(wrap_div(slot_int(top[-1]), slot_int(top[0])));
    }

    break; case Op::POW_I: {
      --top;
      if (top[-1] == 0 and slot_int(top[0]) < 0)
        fail(ip, "integer division by zero (0 to the power " +
             s::to_string(slot_int(top[0])) + ")");
      top[-1] = to_slot(wrap_pow(slot_int(top[-1]), slot_int(top[0])));
    }

    F77I_UNARY(NEG_I, slot_int, wrap_sub(0, a))
    F77I_UNARY(SEXT_1, slot_int, wrap_int(a, 1))
    F77I_UNARY(SEXT_2, slot_int, wrap_int(a, 2))
    F77I_UNARY(SEXT_4, slot_int, wrap_int(a, 4))
    F77I_BINARY(ADD_R4, slot_r4, a + b)
    F77I_BINARY(SUB_R4, slot_r4, a - b)
    F77I_BINARY(MUL_R4, slot_r4, a * b)
    F77I_BINARY(DIV_R4, slot_r4, a / b)
    F77I_BINARY(POW_R4, slot_r4, s::pow(a, b))
    F77I_UNARY(NEG_R4, slot_r4, -a)
    F77I_BINARY(ADD_R8, slot_r8, a + b)
    F77I_BINARY(SUB_R8, slot_r8, a - b)
    F77I_BINARY(MUL_R8, slot_r8, a * b)
    F77I_BINARY(DIV_R8, slot_r8, a / b)
    F77I_BINARY(POW_R8, slot_r8, s::pow(a, b))
    F77I_UNARY(NEG_R8, slot_r8, -a)
    F77I_BINARY(ADD_C8, slot_c8, a + b)
    F77I_BINARY(SUB_C8, slot_c8, a - b)
    F77I_BINARY(MUL_C8, slot_c8, a * b)
    F77I_BINARY(DIV_C8, slot_c8, a / b)
    F77I_BINARY(POW_C8, slot_c8, pow_complex(a, b))
    F77I_UNARY(NEG_C8, slot_c8, -a)
    F77I_COMPLEX16(ADD_C16, a + b)
    F77I_COMPLEX16(SUB_C16, a - b)
    F77I_COMPLEX16(MUL_C16, a * b)
    F77I_COMPLEX16(DIV_C16, a / b)
    F77I_COMPLEX16(POW_C16, pow_complex(a, b))

    break; case Op::NEG_C16:
      put_complex(top - 2, -complex_at(top - 2));

    break; case Op::POWI_R4: {
      float x = slot_r4(top[-2]);
      s::int64_t n = slot_int(*--top);
      top[-1] = to_slot(*ip++ != 0 ? pow_int8(x, n) : pow_int4(x, n));
    }

    break; case Op::POWI_R8: {
      double x = slot_r8(top[-2]);
      s::int64_t n = slot_int(*--top);
      top[-1] = to_slot(*ip++ != 0 ? pow_int8(x, n) : pow_int4(x, n));
    }

    break; case Op::POWI_C8: {
      Complex<float> z = slot_c8(top[-2]);
      s::int64_t n = slot_int(*--top);
      top[-1] = to_slot(*ip++ != 0 ? pow_small(z, n) : pow_int(z, n));
    }

    break; case Op::POWI_C16: {
      Complex<double> z = complex_at(top - 3);
      s::int64_t n = slot_int(*--top);
      put_complex(top - 2, *ip++ != 0 ? pow_small(z, n) : pow_int(z, n));
    }

    F77I_UNARY(I_TO_L, slot_int, a != 0)
    F77I_UNARY(I_TO_R4, slot_int, static_cast<float>(a))
    F77I_UNARY(I_TO_R8, slot_int, static_cast<double>(a))
    F77I_UNARY(R4_TO_I4, slot_r4, s::int64_t{to_integer<s::int32_t>(a)})
    F77I_UNARY(R4_TO_I8, slot_r4, to_integer<s::int64_t>(a))
    F77I_UNARY(R8_TO_I4, slot_r8, s::int64_t{to_integer<s::int32_t>(a)})
    F77I_UNARY(R8_TO_I8, slot_r8, to_integer<s::int64_t>(a))
    F77I_UNARY(R4_TO_R8, slot_r4, static_cast<double>(a))
    F77I_UNARY(R8_TO_R4, slot_r8, static_cast<float>(a))
    F77I_UNARY(R4_TO_C8, slot_r4, (Complex<float>{a, 0}))
    F77I_UNARY(C8_TO_R4, slot_c8, a.re)

    break; case Op::C8_TO_C16: {
      Complex<float> z = slot_c8(top[-1]);
      put_complex(top - 1, {static_cast<double>(z.re),
                            static_cast<double>(z.im)});
      ++top;
    }

    break; case Op::C16_TO_C8: {
      Complex<double> z = complex_at(top - 2);
      --top;
      top[-1] = to_slot(Complex<float>{static_cast<float>(z.re),
                                       static_cast<float>(z.im)});
    }

    break; case Op::C16_TO_R8:
      --top;

    F77I_BINARY(EQ_I, slot_int, a == b)
    F77I_BINARY(NE_I, slot_int, a != b)
    F77I_BINARY(LT_I, slot_int, a < b)
    F77I_BINARY(LE_I, slot_int, a <= b)
    F77I_BINARY(GT_I, slot_int, a > b)
    F77I_BINARY(GE_I, slot_int, a >= b)
    F77I_COMPARE(R4, slot_r4)
    F77I_COMPARE(R8, slot_r8)
    F77I_BINARY(EQ_C8, slot_c8, a == b)
    F77I_BINARY(NE_C8, slot_c8, a != b)

    break; case Op::EQ_C16: case Op::NE_C16: {
      bool equal = complex_at(top - 4) == complex_at(top - 2);
      top -= 3;
      top[-1] = to_slot(equal == (static_cast<Op>(ip[-1]) == Op::EQ_C16));
    }

    F77I_UNARY(NOT, slot_int, a == 0)

    break; case Op::AND:
      if (top[-1] == 0) {
        ip = code + *ip;
      } else {
        --top;
        ++ip;
      }

    break; case Op::OR:
      if (top[-1] != 0) {
        ip = code + *ip;
      } else {
        --top;
        ++ip;
      }

    break; case Op::JUMP:
      ip = code + *ip;

    break; case Op::JUMP_TRUE:
      ip = *--top != 0 ? code + *ip : ip + 1;

    break; case Op::JUMP_FALSE:
      ip = *--top == 0 ? code + *ip : ip + 1;

    break; case Op::SIGN_JUMP_I: {
      s::int64_t v = slot_int(*--top);
      ip = code + ip[v < 0 ? 0 : v == 0 ? 1 : 2];
    }

    break; case Op::SIGN_JUMP_R4:
      ip = code + ip[sign_index(slot_r4(*--top))];

    break; case Op::SIGN_JUMP_R8:
      ip = code + ip[sign_index(slot_r8(*--top))];

    break; case Op::JUMP_TABLE: {
      s::uint32_t count = *ip;
      s::int64_t index = slot_int(*--top);
      ip = index >= 1 and index <= count ? code + ip[index]
                                         : ip + 1 + count;
    }

    break; case Op::JUMP_LABEL: {
      s::int64_t label = slot_int(*--top);
      ip = code + label_target(ip, label);
    }

    break; case Op::DO_I: {
      top -= 3;
      s::int64_t first = slot_int(top[0]);
      s::int64_t last = slot_int(top[1]);
      s::int64_t step = slot_int(top[2]);
      if (step == 0) fail(ip, "the step of a DO loop is zero");
      store_int(storage + ip[0], ip[2], first);
      if (no_iterations(first, last, step)) {
        ip = code + ip[3];
        break;
      }
      store_as(storage + ip[1], iterations(first, last, step));
      store_as(storage + ip[1] + 8, step);
      ip += 4;
    }

    break; case Op::NEXT_I: {
      unsigned char* cells = storage + ip[1];
      s::int64_t v = load_int(storage + ip[0], ip[2]);
      store_int(storage + ip[0], ip[2],
                wrap_add(v, load_as<s::int64_t>(cells + 8)));
      auto left = load_as<s::uint64_t>(cells);
      if (left != 0) store_as(cells, left - 1);
      ip = left != 0 ? code + ip[3] : ip + 4;
    }

    break; case Op::NEXT_I4: {
      unsigned char* cells = storage + ip[1];
      auto step = static_cast<s::uint32_t>(load_as<Slot>(cells + 8));
      store_as(storage + ip[0],
               load_as<s::uint32_t>(storage + ip[0]) + step);
      auto left = load_as<s::uint64_t>(cells);
      if (left != 0) store_as(cells, left - 1);
      ip = left != 0 ? code + ip[2] : ip + 3;
    }

    F77I_REAL_LOOP(R4, float, slot_r4)
    F77I_REAL_LOOP(R8, double, slot_r8)

    break; case Op::UNIT: {
      s::int64_t unit = slot_int(*--top);
      if (unit != 6)
        fail(ip, "output to unit " + s::to_string(unit) +
             " is not supported yet");
    }

    break; case Op::OUT_BEGIN:
      mOutput.begin();

    break; case Op::OUT_I:
      mOutput.integer(slot_int(*--top), *ip++);

    break; case Op::OUT_L:
      mOutput.logical(*--top != 0);

    break; case Op::OUT_R4:
      mOutput.real(slot_r4(*--top));

    break; case Op::OUT_R8:
      mOutput.real(slot_r8(*--top));

    break; case Op::OUT_C8:
      mOutput.complex(slot_c8(*--top));

    break; case Op::OUT_C16:
      top -= 2;
      mOutput.complex(complex_at(top));

    break; case Op::OUT_S:
      top -= 2;
      mOutput.text(text_at(top));

    break; case Op::OUT_ARRAY:
      output_array(mChunk.arrays[*ip++]);

    break; case Op::OUT_END:
      mOutput.end();

    break; case Op::HALT:
      return 0;

    break; case Op::STOP:
      return stop({}, 0, false);

    // the code is an INTEGER*4 for gfortran
    break; case Op::STOP_I: {
      auto status = static_cast<s::int32_t>(slot_int(*--top));
      return stop(s::to_string(status), status);
    }

    break; case Op::STOP_S:
      return stop(text_at(top - 2), 0);

    break; case Op::PAUSE:
      if (not resumed({})) return stop({}, 0, false);

    break; case Op::PAUSE_I:
      if (not resumed(s::to_string(slot_int(*--top))))
        return stop({}, 0, false);

    break; case Op::PAUSE_S:
      top -= 2;
      if (not resumed(text_at(top))) return stop({}, 0, false);

    break; default:
      assert(false); // should never get here
    }
  }
#undef F77I_BINARY
#undef F77I_UNARY
#undef F77I_COMPLEX16
#undef F77I_COMPARE
#undef F77I_REAL_LOOP
}

} // namespace f77i
