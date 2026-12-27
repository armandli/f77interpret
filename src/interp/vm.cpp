#include <vm.h>

#include <cassert>
#include <cfenv>
#include <cmath>
#include <cstring>

#include <algorithm>
#include <bit>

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

// where the address in a slot points
unsigned char* data_at(Slot address) {
  return reinterpret_cast<unsigned char*>(
      static_cast<s::uintptr_t>(address));
}

template <typename T>
Slot address_of(const T* p) {
  return static_cast<Slot>(reinterpret_cast<s::uintptr_t>(p));
}

Ref ref_at(const Slot* at) {
  Ref ref;
  s::memcpy(&ref, at, sizeof ref);
  return ref;
}

void put_ref(Slot* at, Ref ref) { s::memcpy(at, &ref, sizeof ref); }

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

// 0, 1 or 2 for a negative, zero or positive value; a NaN is positive
// (gfortran).
template <typename Real>
s::size_t sign_index(Real v) {
  if (ordered(v, Real(0), v < 0)) return 0;
  return v == 0 ? 1 : 2;
}

// a * b, or the largest value
s::uint64_t product(s::uint64_t a, s::uint64_t b) {
  s::uint64_t all = 0;
  return __builtin_mul_overflow(a, b, &all) ? UINT64_MAX : all;
}

// The steps of fmod(a, b) and remainder(a, b), one for each bit that the
// exponent of a is larger by; none if one of them is zero or not finite.
s::uint64_t modulo_steps(double a, double b) {
  if (a == 0 or b == 0 or not s::isfinite(a) or not s::isfinite(b)) return 0;
  return static_cast<s::uint64_t>(s::max(s::ilogb(a) - s::ilogb(b), 0));
}

// The bytes that VM::spend takes a native to work on besides the elements of
// arrays, which ARRAY_DATA or PRODUCE have paid for.
s::uint64_t native_work(const Native& native, const Slot* args) {
  // as many bytes as make 128 steps a trip
  constexpr s::uint64_t MODULO_BYTES = 2;
  bool text = native.type.type == TY::CHARACTER;
  auto real = [&](s::size_t slot) -> double {
    return native.type.type == TY::REAL ? slot_r4(args[slot])
                                        : slot_r8(args[slot]);
  };
  switch (native.function) {
  // as many steps as their order, an INTEGER*4 for the C library
  case IF::BESSEL_JN: case IF::BESSEL_YN: {
    s::int64_t order = static_cast<s::int32_t>(args[0]);
    return 8 * static_cast<s::uint64_t>(order < 0 ? -order : order);
  }

  case IF::MOD: case IF::MODULO:
    if (native.type.type == TY::INTEGER) return 0;
    return MODULO_BYTES * modulo_steps(real(0), real(1));

  // the rest of a division by a whole turn comes first
  case IF::SIND: case IF::COSD: case IF::TAND: case IF::COTAND:
    return MODULO_BYTES * modulo_steps(real(0), 360);
  case IF::SINPI: case IF::COSPI: case IF::TANPI:
    return MODULO_BYTES * modulo_steps(real(0), 2);

  // one character of a text or none
  case IF::ICHAR: case IF::LEN: case IF::MERGE: case IF::NEW_LINE:
    return 0;

  case IF::INDEX: case IF::SCAN: case IF::VERIFY:
    return product(args[1] + 1, args[3] + 1);

  case IF::LGE: case IF::LGT: case IF::LLE: case IF::LLT:
  case IF::MAX: case IF::MIN:
    return text ? args[1] + args[3] : 0;

  // without elements they make a text of that length
  case IF::MAXVAL: case IF::MINVAL:
    return text ? args[2] : 0;

  // the elements have been paid for; the second slot is their number
  case IF::MAXLOC: case IF::MINLOC:
    return 0;

  case IF::REPEAT:
    return product(args[1], args[2]);

  // SIZE comes first if the result is a text, last if it is none
  case IF::TRANSFER:
    return static_cast<s::uint64_t>(
        s::max<s::int64_t>(slot_int(args[text ? 2 : 0]), 0));

  // of the others with a text, all read it once at most
  default:
    return text ? args[1] : 0;
  }
}

// what the shell gives a program that SIGABRT ends
constexpr int ABORT_STATUS = 134;

constexpr s::string_view RESUME_HELP =
    "To resume execution, type go.  Other input will terminate the job.\n";

} // namespace

VM::VM(
    const Chunk& chunk,
    s::istream& in,
    s::ostream& out,
    s::ostream& err,
    const SourceMap* map,
    VMOptions options)
  : mChunk(chunk),
    mErr(err),
    mMap(map),
    mFiles(in, out, err, options.flush_records, options.session),
    mSystem(mFiles, err, s::move(options.arguments), options.session),
    mMaxElements(options.max_elements),
    mTripsLeft(options.trips),
    mTrace(options.trace)
{
  system = &mSystem;
  mSystem.signals.run = [this] { return run_handlers(); };
}

int VM::run() {
  set_up();
  s::feclearexcept(FE_ALL_EXCEPT);
  try {
    int status = execute_main();
    const IoStatus& files = mFiles.finish();
    if (files.failed()) throw execution_error(files.message);
    return status;
  } catch (...) {
    mFiles.finish();
    throw;
  }
}

int VM::execute_main() {
  mRunning = true;
  try {
    int status = execute(mStack.data());
    mRunning = false;
    return status;
  } catch (const ProgramEnd& end) {
    mRunning = false;
    return end.status;
  } catch (...) {
    mRunning = false;
    throw;
  }
}

const Slot* VM::evaluate() {
  set_up();
  mExact = true;
  execute<true>(mStack.data());
  return mStack.data();
}

// What an instruction makes is paid for where it is read, but for temporary
// arrays, for which make_temporary pays, and for texts that can be longer than
// what they are made from. An opcode or native that is not here costs nothing:
// one that constant expressions can have and that takes longer for some
// operands than for others must be added, a native to native_work.
void VM::spend(const s::uint32_t* ip, const Slot* top) const {
  auto bytes = [&](s::uint32_t operand) -> s::uint64_t {
    if (ip[operand] == NO_ARRAY) return 0;
    const Array& array = mArrays[ip[operand]];
    return product(array.count, element_work(array.size));
  };
  // of the array constructor that is the first operand, what an element gets
  // from one of size bytes: a text can be padded
  auto element_size = [&](s::uint64_t size) -> s::uint64_t {
    s::uint32_t own = mArrays[ip[1]].size;
    return own == NO_LENGTH ? size : s::max<s::uint64_t>(size, own);
  };
  // the length of a text
  auto text = [top](s::ptrdiff_t slot) -> s::uint64_t { return top[-slot]; };
  s::uint64_t all = 0;
  switch (static_cast<Op>(*ip)) {
  case Op::NEXT_I: case Op::NEXT_I4: case Op::NEXT_ELEMENTS:
    return spend(ip, 1);

  case Op::ARRAY_DATA: case Op::FILL: case Op::COPY: case Op::GATHER:
    all = bytes(1);

  break; case Op::APPEND_ARRAY: {
    const Array& source = mArrays[ip[2]];
    all = product(source.count, element_work(element_size(source.size)));
  }

  break; case Op::SECTION_LIST:
    // SECTION_AT's operands and the dimensions are before the vectors
    for (s::uint32_t i = 8; i < 2 + ip[1]; ++i)
      all += bytes(i);

  break; case Op::PRODUCE: {
    auto f = static_cast<IF>(ip[1]);
    // only the shape is read
    if (f == IF::SHAPE or f == IF::LBOUND or f == IF::UBOUND) return;
    for (s::uint32_t i = 5; i < 9; ++i)
      all += bytes(i);
    if (f != IF::MATMUL) break;
    // each element of the first argument is multiplied by as many of the
    // second as that has columns, or rows if it is transposed
    const Array& b = mArrays[ip[6]];
    bool transposed = (ip[4] & PRODUCE_TRANSPOSED_B) != 0;
    if (b.rank == 2)
      all += product(bytes(5), b.dims[transposed ? 0 : 1].declared());
  }

  break; case Op::APPEND_S:
    all = element_size(text(1));

  // FIT_S has the length of the copy there
  break; case Op::FIT_S: case Op::ARG_TEXT:
    all = text(1);

  break; case Op::ARG_COPY:
    all = ref_at(top - 2).extent;

  break; case Op::COMPARE_S: case Op::STORE_S:
    all = text(1) + text(3);

  break; case Op::CONCAT:
    for (s::uint32_t i = 0; i < ip[1]; ++i)
      all += text(1 + 2 * s::ptrdiff_t{i});

  break; case Op::NATIVE: {
    const Native& native = mNatives[ip[1]];
    all = native_work(native, top - native.pops);
  }

  break; default:
    return;
  }
  spend(ip, all / TRIP_BYTES);
}

void VM::check_exact(const s::uint32_t* ip, const Slot* top) const {
  if (mTripsLeft != nullptr) [[unlikely]] spend(ip, top);
  auto op = static_cast<Op>(*ip);
  if (op == Op::NATIVE) {
    const Native& native = mNatives[ip[1]];
    check_exact(ip, native, top - native.pops);
  } else if (s::size_t size = exceeded_size(op, top); size != 0) {
    fail(ip, range_error(size));
  }
}

void VM::trace(const s::uint32_t* ip, const Slot* top) const {
  if (mExact) return check_exact(ip, top);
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

// The address and the number of the elements of an array, which follow each
// other from there on.
void VM::put_array(const s::uint32_t* ip, s::uint32_t index, Slot* at) const {
  const Array& array = mArrays[index];
  at[0] = array.address;
  at[1] = array.count;
  // at does not leave this function: execute() needs no stack guard then
  if (array.strided) at[0] = copy_address(index);
  check_extent(ip, index);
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
  // in a function of an output list: its record is lost (gfortran)
  mFiles.finish();
  if (not note.empty())
    mErr << "Note: The following floating-point exceptions are signalling:"
         << note << "\n";
  if (message) mErr << "STOP " << code << "\n";
  mErr.flush();
  // the parent process sees the low 8 bits
  return status & 0xFF;
}

// EXIT and ABORT: the output, then the message on the error stream.
int VM::end(s::string_view message, int status) {
  mFiles.finish();
  mErr << message << s::flush;
  return status;
}

// PAUSE: whether the next three characters of input are "go" and a newline,
// as gfortran reads them.
bool VM::resumed(s::string_view code) {
  mFiles.flush(6);
  mErr << "PAUSE " << code << "\n" << RESUME_HELP << s::flush;
  s::string answer;
  while (answer.size() < 3 and not answer.ends_with('\n')) {
    int c = mFiles.input_character();
    if (c < 0) break;
    answer += static_cast<char>(c);
  }
  if (answer != "go\n") return false;
  mErr << "RESUMED\n" << s::flush;
  return true;
}

template <bool TRACE>
int VM::execute(Slot* top) {
  const s::uint32_t* const code = mChunk.code.data();
  const Slot* const constants = mChunk.constants.data();
  unsigned char* const storage = mStorage.get();
  const Array* const arrays = mArrays.data();
  Ref* const refs = mRefs.data();
  const s::uint32_t* ip = mUnit->entry;

  // Every handler ends with a jump of its own to the next one's (direct
  // threading, an extension of GCC and Clang): up to twice as fast as a
  // switch in a loop, whose handlers all return to one jump.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
  static const void* const handlers[] = {
#define F77I_OP(name, operands, pops, pushes) &&on_##name,
      F77I_OPS
#undef F77I_OP
  };
#define F77I_NEXT()                                                           \
  do {                                                                        \
    if constexpr (TRACE) trace(ip, top);                                      \
    goto *handlers[*ip++];                                                    \
  } while (false)

  // opcodes with one result from two operands of one slot, or from one
#define F77I_BINARY(name, get, expression)                                    \
  F77I_NEXT(); on_##name: {                                                   \
    auto a = get(top[-2]);                                                    \
    auto b = get(top[-1]);                                                    \
    top[-2] = to_slot(expression);                                            \
    --top;                                                                    \
  }
#define F77I_UNARY(name, get, expression)                                     \
  F77I_NEXT(); on_##name: {                                                   \
    auto a = get(top[-1]);                                                    \
    top[-1] = to_slot(expression);                                            \
  }
#define F77I_COMPLEX16(name, expression)                                      \
  F77I_NEXT(); on_##name: {                                                   \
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
  // a scalar dummy of bytes bytes; p is where it is
#define F77I_REF_LOAD(name, value, bytes)                                     \
  F77I_NEXT(); on_##name: {                                                   \
    const Ref& ref = refs[*ip++];                                             \
    if (ref.extent < bytes) bad_ref(ip, ip[-1], bytes);                       \
    const unsigned char* p = data_at(ref.address);                            \
    *top++ = value;                                                           \
  }
#define F77I_REF_STORE(name, type)                                            \
  F77I_NEXT(); on_##name: {                                                   \
    const Ref& ref = refs[*ip++];                                             \
    if (ref.extent < sizeof(type)) bad_ref(ip, ip[-1], sizeof(type));         \
    store_as(data_at(ref.address), static_cast<type>(*--top));                \
  }
  // DO and its NEXT for a REAL or DOUBLE PRECISION variable; the count of
  // iterations is the truncated quotient, as gfortran computes it
#define F77I_REAL_LOOP(suffix, Real, get)                                     \
  F77I_NEXT(); on_DO_##suffix: {                                              \
    top -= 3;                                                                 \
    Real first = get(top[0]);                                                 \
    Real last = get(top[1]);                                                  \
    Real step = get(top[2]);                                                  \
    if (step == 0) fail(ip, "the step of a DO loop is zero");                 \
    store_as(storage + ip[0], first);                                         \
    if (no_iterations(first, last, step)) {                                   \
      ip = code + ip[2];                                                      \
      F77I_NEXT();                                                            \
    }                                                                         \
    store_as(storage + ip[1], static_cast<s::uint64_t>(                       \
        to_integer<s::int64_t>((last - first) / step)));                      \
    store_as(storage + ip[1] + 8, step);                                      \
    ip += 3;                                                                  \
  }                                                                           \
  F77I_NEXT(); on_NEXT_##suffix: {                                            \
    unsigned char* cells = storage + ip[1];                                   \
    store_as(storage + ip[0], load_as<Real>(storage + ip[0]) +                \
                                  load_as<Real>(cells + 8));                  \
    auto left = load_as<s::uint64_t>(cells);                                  \
    if (left != 0) store_as(cells, left - 1);                                 \
    ip = left != 0 ? code + ip[2] : ip + 3;                                   \
  }

  F77I_NEXT();

  on_CONST_I: on_CONST_L: on_CONST_R4: on_CONST_R8: on_CONST_C8:
    *top++ = constants[*ip++];

  F77I_NEXT(); on_CONST_S:
    put_text(top, mChunk.text.data() + ip[0], ip[1]);
    top += 2;
    ip += 2;

  F77I_NEXT(); on_LOAD_I1:
    *top++ = to_slot(s::int64_t{load_as<s::int8_t>(storage + *ip++)});

  F77I_NEXT(); on_LOAD_I2:
    *top++ = to_slot(s::int64_t{load_as<s::int16_t>(storage + *ip++)});

  F77I_NEXT(); on_LOAD_I4:
    *top++ = to_slot(s::int64_t{load_as<s::int32_t>(storage + *ip++)});

  F77I_NEXT(); on_LOAD_R4:
    *top++ = load_as<s::uint32_t>(storage + *ip++);

  F77I_NEXT(); on_LOAD_8:
    *top++ = load_as<Slot>(storage + *ip++);

  F77I_NEXT(); on_LOAD_16:
    s::memcpy(top, storage + *ip++, 16);
    top += 2;

  F77I_NEXT(); on_STORE_1:
    store_as(storage + *ip++, static_cast<s::uint8_t>(*--top));

  F77I_NEXT(); on_STORE_2:
    store_as(storage + *ip++, static_cast<s::uint16_t>(*--top));

  F77I_NEXT(); on_STORE_4:
    store_as(storage + *ip++, static_cast<s::uint32_t>(*--top));

  F77I_NEXT(); on_STORE_8:
    store_as(storage + *ip++, *--top);

  F77I_NEXT(); on_STORE_16:
    top -= 2;
    s::memcpy(storage + *ip++, top, 16);

  F77I_REF_LOAD(LOADA_I1, to_slot(s::int64_t{load_as<s::int8_t>(p)}), 1)
  F77I_REF_LOAD(LOADA_I2, to_slot(s::int64_t{load_as<s::int16_t>(p)}), 2)
  F77I_REF_LOAD(LOADA_I4, to_slot(s::int64_t{load_as<s::int32_t>(p)}), 4)
  F77I_REF_LOAD(LOADA_R4, load_as<s::uint32_t>(p), 4)
  F77I_REF_LOAD(LOADA_8, load_as<Slot>(p), 8)

  F77I_NEXT(); on_LOADA_16: {
    s::uint32_t ref = *ip++;
    if (refs[ref].extent < 16) bad_ref(ip, ref, 16);
    s::memcpy(top, data_at(refs[ref].address), 16);
    top += 2;
  }

  F77I_REF_STORE(STOREA_1, s::uint8_t)
  F77I_REF_STORE(STOREA_2, s::uint16_t)
  F77I_REF_STORE(STOREA_4, s::uint32_t)
  F77I_REF_STORE(STOREA_8, s::uint64_t)

  F77I_NEXT(); on_STOREA_16: {
    s::uint32_t ref = *ip++;
    if (refs[ref].extent < 16) bad_ref(ip, ref, 16);
    top -= 2;
    s::memcpy(data_at(refs[ref].address), top, 16);
  }

  F77I_NEXT(); on_ELEM1: {
    const Array& array = arrays[*ip++];
    const ArrayDim& d = array.dims[0];
    Slot i = top[-1] - static_cast<Slot>(d.lower);
    if (i >= d.extent) bad_index(ip, ip[-1], 0, slot_int(top[-1]));
    top[-1] = array.address + i * d.stride;
  }

  F77I_NEXT(); on_ELEM2: {
    const Array& array = arrays[*ip++];
    const ArrayDim* d = array.dims;
    Slot i = top[-2] - static_cast<Slot>(d[0].lower);
    Slot j = top[-1] - static_cast<Slot>(d[1].lower);
    if (i >= d[0].extent) bad_index(ip, ip[-1], 0, slot_int(top[-2]));
    if (j >= d[1].extent) bad_index(ip, ip[-1], 1, slot_int(top[-1]));
    --top;
    Slot offset = i * d[0].stride + j * d[1].stride;
    if (offset + array.size > array.extent) bad_element(ip, ip[-1]);
    top[-1] = array.address + offset;
  }

  F77I_NEXT(); on_ELEM: {
    const Array& array = arrays[*ip++];
    top -= array.rank;
    Slot offset = 0;
    for (s::size_t i = 0; i < array.rank; ++i) {
      const ArrayDim& d = array.dims[i];
      Slot index = top[i] - static_cast<Slot>(d.lower);
      if (index >= d.extent) bad_index(ip, ip[-1], i, slot_int(top[i]));
      offset += index * d.stride;
    }
    if (offset + array.size > array.extent) bad_element(ip, ip[-1]);
    *top++ = array.address + offset;
  }

  F77I_NEXT(); on_LOADX_I1:
    top[-1] = to_slot(s::int64_t{load_as<s::int8_t>(data_at(top[-1]))});

  F77I_NEXT(); on_LOADX_I2:
    top[-1] = to_slot(s::int64_t{load_as<s::int16_t>(data_at(top[-1]))});

  F77I_NEXT(); on_LOADX_I4:
    top[-1] = to_slot(s::int64_t{load_as<s::int32_t>(data_at(top[-1]))});

  F77I_NEXT(); on_LOADX_R4:
    top[-1] = load_as<s::uint32_t>(data_at(top[-1]));

  F77I_NEXT(); on_LOADX_8:
    top[-1] = load_as<Slot>(data_at(top[-1]));

  F77I_NEXT(); on_LOADX_16:
    s::memcpy(top - 1, data_at(top[-1]), 16);
    ++top;

  F77I_NEXT(); on_STOREX_1:
    top -= 2;
    store_as(data_at(top[1]), static_cast<s::uint8_t>(top[0]));

  F77I_NEXT(); on_STOREX_2:
    top -= 2;
    store_as(data_at(top[1]), static_cast<s::uint16_t>(top[0]));

  F77I_NEXT(); on_STOREX_4:
    top -= 2;
    store_as(data_at(top[1]), static_cast<s::uint32_t>(top[0]));

  F77I_NEXT(); on_STOREX_8:
    top -= 2;
    store_as(data_at(top[1]), top[0]);

  F77I_NEXT(); on_STOREX_16:
    top -= 3;
    s::memcpy(data_at(top[2]), top, 16);

  F77I_NEXT(); on_REF_S:
    put_text(top, storage + ip[0], ip[1]);
    top += 2;
    ip += 2;

  F77I_NEXT(); on_REFX_S:
    top[0] = *ip++;
    ++top;

  F77I_NEXT(); on_REFA_S: {
    const Ref& ref = refs[*ip++];
    if (ref.length > ref.extent) bad_ref(ip, ip[-1], ref.length);
    top[0] = ref.address;
    top[1] = ref.length;
    top += 2;
  }

  F77I_NEXT(); on_REFAX_S:
    top[0] = refs[*ip++].length;
    ++top;

  F77I_NEXT(); on_REF_TEXT:
    top[-1] = ref_at(top - 2).length;

  F77I_NEXT(); on_SUBSTR: {
    s::uint32_t given = *ip++;
    const s::string& name = mChunk.names[*ip++];
    s::int64_t last = (given & SUBSTR_LAST) != 0 ? slot_int(*--top) : -1;
    s::int64_t first = (given & SUBSTR_FIRST) != 0 ? slot_int(*--top) : 1;
    s::string_view text = text_at(top - 2);
    auto length = static_cast<s::int64_t>(text.size());
    if ((given & SUBSTR_LAST) == 0) last = length;
    if (first > last) {
      put_text(top - 2, text.data(), 0);
      F77I_NEXT();
    }
    if (first < 1 or last > length)
      fail(ip, "the substring (" + s::to_string(first) + ":" +
           s::to_string(last) + ") of '" + name + "' is outside its " +
           s::to_string(length) + " characters");
    put_text(top - 2, text.data() + (first - 1),
             static_cast<s::size_t>(last - first + 1));
  }

  F77I_NEXT(); on_CONCAT: {
    s::size_t slots = 2 * s::size_t{*ip++};
    top -= slots;
    s::size_t size = 0;
    for (s::size_t i = 0; i < slots; i += 2)
      size += static_cast<s::size_t>(top[i + 1]);
    char* text = temp_text(ip, size);
    char* p = text;
    for (s::size_t i = 0; i < slots; i += 2) {
      s::string_view part = text_at(top + i);
      p = s::copy(part.begin(), part.end(), p);
    }
    put_text(top, text, size);
    top += 2;
  }

  F77I_NEXT(); on_COMPARE_S:
    top -= 4;
    *top = to_slot(s::int64_t{compare_text(text_at(top),
                                           text_at(top + 2))});
    ++top;

  // the value may overlap the variable: C(2:5) = C(1:4)
  F77I_NEXT(); on_STORE_S: {
    top -= 4;
    s::string_view value = text_at(top);
    s::string_view target = text_at(top + 2);
    auto* to = const_cast<char*>(target.data());
    s::size_t size = s::min(value.size(), target.size());
    s::memmove(to, value.data(), size);
    s::memset(to + size, ' ', target.size() - size);
  }

  F77I_NEXT(); on_FREE_TEMPS:
    mTemps.release(mUnit->temps);

  F77I_NEXT(); on_FIT_S: {
    auto want = static_cast<s::size_t>(*--top);
    s::string_view text = text_at(top - 2);
    char* to = temp_text(ip, want);
    s::size_t size = s::min(text.size(), want);
    s::memcpy(to, text.data(), size);
    s::memset(to + size, ' ', want - size);
    put_text(top - 2, to, want);
  }

  F77I_BINARY(ADD_I4, slot_int, wrap_int(a + b, 4))
  F77I_BINARY(SUB_I4, slot_int, wrap_int(a - b, 4))
  F77I_BINARY(MUL_I4, slot_int, wrap_int(a * b, 4))
  F77I_BINARY(ADD_I, slot_int, wrap_add(a, b))
  F77I_BINARY(SUB_I, slot_int, wrap_sub(a, b))
  F77I_BINARY(MUL_I, slot_int, wrap_mul(a, b))

  F77I_NEXT(); on_DIV_I: {
    --top;
    if (top[0] == 0) fail(ip, "integer division by zero");
    top[-1] = to_slot(wrap_div(slot_int(top[-1]), slot_int(top[0])));
  }

  F77I_NEXT(); on_MOD_I: {
    --top;
    if (top[0] == 0) fail(ip, "integer division by zero");
    top[-1] = to_slot(wrap_mod(slot_int(top[-1]), slot_int(top[0])));
  }

  F77I_NEXT(); on_POW_I: {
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

  F77I_NEXT(); on_NEG_C16:
    put_complex(top - 2, -complex_at(top - 2));

  F77I_NEXT(); on_POWI_R4: {
    float x = slot_r4(top[-2]);
    s::int64_t n = slot_int(*--top);
    top[-1] = to_slot(*ip++ != 0 ? pow_int8(x, n) : pow_int4(x, n));
  }

  F77I_NEXT(); on_POWI_R8: {
    double x = slot_r8(top[-2]);
    s::int64_t n = slot_int(*--top);
    top[-1] = to_slot(*ip++ != 0 ? pow_int8(x, n) : pow_int4(x, n));
  }

  F77I_NEXT(); on_POWI_C8: {
    Complex<float> z = slot_c8(top[-2]);
    s::int64_t n = slot_int(*--top);
    top[-1] = to_slot(*ip++ != 0 ? pow_small(z, n) : pow_int(z, n));
  }

  F77I_NEXT(); on_POWI_C16: {
    Complex<double> z = complex_at(top - 3);
    s::int64_t n = slot_int(*--top);
    put_complex(top - 2, *ip++ != 0 ? pow_small(z, n) : pow_int(z, n));
  }

  F77I_UNARY(ABS_I4, slot_int, wrap_int(a < 0 ? -a : a, 4))
  F77I_UNARY(ABS_R4, slot_r4, s::fabs(a))
  F77I_UNARY(ABS_R8, slot_r8, s::fabs(a))
  F77I_UNARY(SQRT_R4, slot_r4, s::sqrt(a))
  F77I_UNARY(SQRT_R8, slot_r8, s::sqrt(a))
  F77I_BINARY(MAX_I, slot_int, s::max(a, b))
  F77I_BINARY(MIN_I, slot_int, s::min(a, b))
  F77I_BINARY(MAX_R4, slot_r4, s::fmax(b, a))
  F77I_BINARY(MIN_R4, slot_r4, s::fmin(b, a))
  F77I_BINARY(MAX_R8, slot_r8, s::fmax(b, a))
  F77I_BINARY(MIN_R8, slot_r8, s::fmin(b, a))
  F77I_BINARY(AND_I, slot_int, a & b)
  F77I_BINARY(OR_I, slot_int, a | b)
  F77I_BINARY(XOR_I, slot_int, a ^ b)

  F77I_NEXT(); on_NATIVE: {
    const Native& native = mNatives[*ip++];
    mNativeIp = ip;
    top -= native.pops;
    native.call(*this, top);
    top += native.pushes;
  }

  F77I_NEXT(); on_DROP:
    --top;

  F77I_NEXT(); on_BOUND: {
    s::uint32_t index = *ip++;
    top[-1] = to_slot(array_bound(ip, index, *ip, slot_int(top[-1])));
    ++ip;
  }

  F77I_NEXT(); on_ARRAY_DATA:
    put_array(ip, *ip, top);
    ++ip;
    top += 2;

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

  F77I_NEXT(); on_C8_TO_C16: {
    Complex<float> z = slot_c8(top[-1]);
    put_complex(top - 1, {static_cast<double>(z.re),
                          static_cast<double>(z.im)});
    ++top;
  }

  F77I_NEXT(); on_C16_TO_C8: {
    Complex<double> z = complex_at(top - 2);
    --top;
    top[-1] = to_slot(Complex<float>{static_cast<float>(z.re),
                                     static_cast<float>(z.im)});
  }

  F77I_NEXT(); on_C16_TO_R8:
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

  F77I_NEXT(); on_EQ_C16: on_NE_C16: {
    bool equal = complex_at(top - 4) == complex_at(top - 2);
    top -= 3;
    top[-1] = to_slot(equal == (static_cast<Op>(ip[-1]) == Op::EQ_C16));
  }

  F77I_UNARY(NOT, slot_int, a == 0)

  F77I_NEXT(); on_AND:
    if (top[-1] == 0) {
      ip = code + *ip;
    } else {
      --top;
      ++ip;
    }

  F77I_NEXT(); on_OR:
    if (top[-1] != 0) {
      ip = code + *ip;
    } else {
      --top;
      ++ip;
    }

  F77I_NEXT(); on_JUMP:
    ip = code + *ip;

  F77I_NEXT(); on_JUMP_TRUE:
    ip = *--top != 0 ? code + *ip : ip + 1;

  F77I_NEXT(); on_JUMP_FALSE:
    ip = *--top == 0 ? code + *ip : ip + 1;

  F77I_NEXT(); on_SIGN_JUMP_I: {
    s::int64_t v = slot_int(*--top);
    ip = code + ip[v < 0 ? 0 : v == 0 ? 1 : 2];
  }

  F77I_NEXT(); on_SIGN_JUMP_R4:
    ip = code + ip[sign_index(slot_r4(*--top))];

  F77I_NEXT(); on_SIGN_JUMP_R8:
    ip = code + ip[sign_index(slot_r8(*--top))];

  F77I_NEXT(); on_JUMP_TABLE: {
    s::uint32_t count = *ip;
    s::int64_t index = slot_int(*--top);
    ip = index >= 1 and index <= count ? code + ip[index]
                                       : ip + 1 + count;
  }

  F77I_NEXT(); on_JUMP_LABEL: {
    s::int64_t label = slot_int(*--top);
    ip = code + label_target(ip, label);
  }

  F77I_NEXT(); on_DO_I: {
    top -= 3;
    s::int64_t first = slot_int(top[0]);
    s::int64_t last = slot_int(top[1]);
    s::int64_t step = slot_int(top[2]);
    if (step == 0) fail(ip, "the step of a DO loop is zero");
    store_int(storage + ip[0], ip[2], first);
    if (no_iterations(first, last, step)) {
      ip = code + ip[3];
      F77I_NEXT();
    }
    store_as(storage + ip[1], iterations(first, last, step));
    store_as(storage + ip[1] + 8, step);
    ip += 4;
  }

  F77I_NEXT(); on_NEXT_I: {
    unsigned char* cells = storage + ip[1];
    s::int64_t v = load_int(storage + ip[0], ip[2]);
    store_int(storage + ip[0], ip[2],
              wrap_add(v, load_as<s::int64_t>(cells + 8)));
    auto left = load_as<s::uint64_t>(cells);
    if (left != 0) store_as(cells, left - 1);
    ip = left != 0 ? code + ip[3] : ip + 4;
  }

  F77I_NEXT(); on_NEXT_I4: {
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

  F77I_NEXT(); on_UNIT:
    // no program's unit is the STANDARD one
    mControl.unit = s::max(slot_int(*--top), IoControl::STANDARD + 1);

  F77I_NEXT(); on_SPEC:
    top -= 2;
    mSpecs.set(static_cast<SP>(*ip++), text_at(top));

  F77I_NEXT(); on_REC:
    mControl.rec = slot_int(*--top);
    mControl.has_rec = true;

  F77I_NEXT(); on_RECL:
    mSpecs.recl = slot_int(*--top);

  F77I_NEXT(); on_UNFORMATTED:
    mControl.formatted = false;

  F77I_NEXT(); on_INTERNAL:
    top -= 2;
    mControl.file = const_cast<char*>(text_at(top).data());
    mControl.record = text_at(top).size();
    mControl.records = 1;

  F77I_NEXT(); on_INTERNAL_ARRAY: {
    const Array& array = arrays[*ip];
    Slot at[2];
    put_array(ip, *ip, at);
    ++ip;
    if (array.strided)
      mControl.places = ElementPlaces{array.address, array.dims, array.rank};
    mControl.file = reinterpret_cast<char*>(data_at(at[0]));
    mControl.record = array.size;
    mControl.records = at[1];
    mControl.array = true;
  }

  F77I_NEXT(); on_IOSTAT: {
    top -= 2;
    Ref ref = ref_at(top);
    if (ref.extent < *ip++) fail(ip, "the variable of IOSTAT= has no storage");
    mControl.errors.iostat = data_at(ref.address);
    mControl.errors.iostat_size = ip[-1];
  }

  F77I_NEXT(); on_FORMAT:
    mControl.format = &mChunk.formats[*ip++];

  F77I_NEXT(); on_FORMAT_TEXT:
    top -= 2;
    mControl.format = &run_time_format(text_at(top), *ip++);

  F77I_NEXT(); on_FORMAT_REF: {
    top -= 2;
    Ref ref = ref_at(top);
    auto* text = reinterpret_cast<const char*>(data_at(ref.address));
    mControl.format = &run_time_format({text, ref.extent}, *ip++);
  }

  F77I_NEXT(); on_FORMAT_ARRAY: {
    Slot at[2];
    put_array(ip, ip[0], at);
    auto* text = reinterpret_cast<const char*>(data_at(at[0]));
    mControl.format = &run_time_format(
        {text, static_cast<s::size_t>(at[1] * arrays[ip[0]].size)}, ip[1]);
    ip += 2;
  }

  F77I_NEXT(); on_FORMAT_LABEL: {
    s::int64_t label = slot_int(*--top);
    mControl.format = &label_format(ip, *ip, label);
    ++ip;
  }

  F77I_NEXT(); on_OUT_BEGIN:
    begin_output(ip, *ip);
    ++ip;

  F77I_NEXT(); on_OUT_I:
    mStatement->output->integer(slot_int(*--top), *ip++);
    check_statement(ip);

  F77I_NEXT(); on_OUT_L:
    mStatement->output->logical(*--top != 0, *ip++);
    check_statement(ip);

  F77I_NEXT(); on_OUT_R4:
    mStatement->output->real(slot_r4(*--top));
    check_statement(ip);

  F77I_NEXT(); on_OUT_R8:
    mStatement->output->real(slot_r8(*--top));
    check_statement(ip);

  F77I_NEXT(); on_OUT_C8:
    mStatement->output->complex(slot_c8(*--top));
    check_statement(ip);

  F77I_NEXT(); on_OUT_C16:
    top -= 2;
    mStatement->output->complex(complex_at(top));
    check_statement(ip);

  F77I_NEXT(); on_OUT_S:
    top -= 2;
    mStatement->output->text(text_at(top));
    check_statement(ip);

  F77I_NEXT(); on_OUT_ARRAY:
    output_array(ip, *ip);
    ++ip;
    check_statement(ip);

  F77I_NEXT(); on_OUT_REF: {
    top -= 2;
    Ref ref = ref_at(top);
    if (ref.extent < *ip++)
      fail(ip, "an item of the output list has no storage");
    mStatement->raw_output.bytes(data_at(ref.address), ip[-1]);
    check_statement(ip);
  }

  F77I_NEXT(); on_OUT_END:
    end_output(ip);

  F77I_NEXT(); on_IN_BEGIN:
    begin_input(ip, *ip);
    ++ip;

  F77I_NEXT(); on_IN_ITEM:
    top -= 2;
    input_item(ip, ref_at(top), static_cast<TY>(ip[0]), ip[1]);
    ip += 2;
    check_statement(ip);

  F77I_NEXT(); on_IN_ARRAY:
    input_array(ip, *ip);
    ++ip;
    check_statement(ip);

  F77I_NEXT(); on_IN_END:
    end_input(ip);

  F77I_NEXT(); on_JUMP_FAILED:
    ip = mStatement->editor->failed() ? code + *ip : ip + 1;

  F77I_NEXT(); on_OPEN: on_CLOSE: on_REWIND: on_BACKSPACE: on_ENDFILE:
  on_INQUIRE: on_INQUIRE_FILE:
    file_statement(ip, static_cast<Op>(ip[-1]), *ip);
    ++ip;

  F77I_NEXT(); on_ANSWER:
    top -= 2;
    answer(ip, ref_at(top), static_cast<AN>(ip[0]), ip[1]);
    ip += 2;

  F77I_NEXT(); on_JUMP_ERROR:
    ip = static_cast<int>(mLastError) > 0 ? code + *ip : ip + 1;

  F77I_NEXT(); on_JUMP_END:
    ip = mLastError == IoError::END_OF_FILE ? code + *ip : ip + 1;

  F77I_NEXT(); on_ARG_CELL:
    put_ref(top, Ref{address_of(storage + ip[0]), ip[1], ip[2]});
    top += 2;
    ip += 3;

  F77I_NEXT(); on_ARG_REF:
    put_ref(top, refs[*ip++]);
    top += 2;

  F77I_NEXT(); on_ARG_ELEM:
    put_ref(top - 1, element_ref(arrays[*ip++], top[-1]));
    ++top;

  F77I_NEXT(); on_ARG_SUBSTR: {
    s::uint32_t given = *ip++;
    ++ip;
    s::int64_t last = (given & SUBSTR_LAST) != 0 ? slot_int(*--top) : -1;
    s::int64_t first = (given & SUBSTR_FIRST) != 0 ? slot_int(*--top) : 1;
    Ref ref = ref_at(top - 2);
    if ((given & SUBSTR_LAST) == 0) last = ref.length;
    put_ref(top - 2, substring_ref(ip, ref, first, last));
  }

  F77I_NEXT(); on_ARG_TEXT:
    put_ref(top - 2, copy_ref(ip, text_at(top - 2)));

  F77I_NEXT(); on_ARG_COPY: {
    Ref ref = ref_at(top - 2);
    auto* data = reinterpret_cast<const char*>(data_at(ref.address));
    ref.address = copy_ref(ip, {data, ref.extent}).address;
    put_ref(top - 2, ref);
  }

  F77I_NEXT(); on_ARG_UNIT:
    put_ref(top - 1, Ref{address_of(&mUnits[*ip++]), 0,
                         static_cast<s::uint32_t>(top[-1])});
    ++top;

  F77I_NEXT(); on_RESULT_S: {
    auto size = static_cast<s::uint32_t>(top[-1]);
    s::uint32_t extent = s::max(size, *ip++);
    char* text = temp_text(ip, extent);
    s::memset(text, ' ', extent);
    put_text(top - 1, text, size);
    put_ref(top + 1, Ref{address_of(text), extent, size});
    top += 3;
  }

  F77I_NEXT(); on_CALL:
    top -= 2 * s::size_t{ip[1]};
    ip = call(mUnits[ip[0]], top, ip[1], ip + 2);

  F77I_NEXT(); on_CALL_REF:
    top -= 2 * s::size_t{ip[1]};
    ip = call(dummy_procedure(ip), top, ip[1], ip + 4);

  F77I_NEXT(); on_RESULT_X:
    *top++ = mReturned->result;

  F77I_NEXT(); on_RETURN:
    mTemps.release(mUnit->temps);
    mUnit->owner->active = false;
    mReturned = mUnit;
    ip = mUnit->return_ip;
    mUnit = mUnit->caller;

  F77I_NEXT(); on_SET_INDEX:
    mUnit->index = *--top;

  F77I_NEXT(); on_RETURN_INDEX:
    *top++ = mReturned->index;

  F77I_NEXT(); on_CALL_FUNC: {
    s::uint32_t function = *ip++;
    mReturns[function] = ip;
    ip = code + mChunk.functions[function].entry;
  }

  F77I_NEXT(); on_RETURN_FUNC:
    ip = mReturns[*ip];

  F77I_NEXT(); on_LENGTH: {
    const Ref& ref = refs[*ip++];
    if (ref.length == NO_LENGTH) bad_length(ip, ip[-1]);
    *top++ = ref.length;
  }

  F77I_NEXT(); on_SET_LENGTH: {
    s::uint32_t ref = *ip++;
    set_length(ip, ref, slot_int(*--top));
  }

  F77I_NEXT(); on_SET_TEXT: {
    top -= 2;
    auto size = static_cast<s::uint32_t>(top[1]);
    refs[*ip++] = Ref{top[0], size, size};
  }

  F77I_NEXT(); on_ALLOCATE: {
    Ref& ref = refs[*ip++];
    ref.address = automatic(ip, ip[-1], ref.length, true);
    ref.extent = ref.length;
  }

  F77I_NEXT(); on_SHAPE: {
    s::uint32_t index = *ip++;
    top -= 2 * s::popcount(mChunk.arrays[index].adjustable);
    bind(ip, index, top);
  }

  F77I_NEXT(); on_BIND: {
    s::uint32_t index = *ip++;
    bind(ip, index, top);
  }

  F77I_NEXT(); on_CLEAR:
    clear(mChunk.units[*ip++]);

  F77I_NEXT(); on_COPY_REF:
    s::fill_n(refs + ip[1], ip[2], refs[ip[0]]);
    ip += 3;

  F77I_NEXT(); on_LOSE_REF:
    refs[*ip++] = no_ref(mLost);

  F77I_NEXT(); on_HALT:
    return 0;

  F77I_NEXT(); on_SUSPEND:
    return SUSPENDED;

  F77I_NEXT(); on_POLL:
    mPollIp = ip++;
    if (signals_pending != 0) run_handlers();

  F77I_NEXT(); on_HANDLER:
    top[-2] = to_slot(handler_unit(ip, top - 2));
    --top;

  F77I_NEXT(); on_STOP:
    return stop({}, 0, false);

  // the code is an INTEGER*4 for gfortran
  F77I_NEXT(); on_STOP_I: {
    auto status = static_cast<s::int32_t>(slot_int(*--top));
    return stop(s::to_string(status), status);
  }

  F77I_NEXT(); on_STOP_S:
    return stop(text_at(top - 2), 0);

  F77I_NEXT(); on_EXIT:
    return end({}, static_cast<int>(top[-1] & 0xFF));

  F77I_NEXT(); on_ABORT:
    return end("\nProgram aborted.\n", ABORT_STATUS);

  F77I_NEXT(); on_FILL:
    fill_array(ip);
    ip += 2;

  F77I_NEXT(); on_COPY:
    copy_array(ip);
    ip += 2;

  F77I_NEXT(); on_ELEMENTS:
    ip = open_elements(ip) ? ip + 1 + ip[0] : code + ip[3];

  F77I_NEXT(); on_SECTION:
    top -= s::popcount(ip[3]) + s::popcount(ip[4]) + s::popcount(ip[5]);
    open_section(ip, top);
    ip += 6;

  F77I_NEXT(); on_SECTION_AT:
    top -= arrays[ip[1]].rank - s::popcount(ip[2]) + s::popcount(ip[3]);
    place_section(ip, top);
    ip += 5;

  F77I_NEXT(); on_GATHER:
    gather(ip);
    ip += 2;

  F77I_NEXT(); on_SCATTER:
    if (arrays[*ip].strided)
      scatter(ip, *ip, refs[mChunk.arrays[*ip].ref].address);
    ++ip;

  F77I_NEXT(); on_SECTION_LIST:
    top -= arrays[ip[2]].rank - s::popcount(ip[3]) - s::popcount(ip[6]) +
           s::popcount(ip[4]);
    open_list_section(ip, top);
    ip += 1 + ip[0];

  F77I_NEXT(); on_PRODUCE:
    top -= product_slots(static_cast<IF>(*ip));
    produce(ip, top);
    ip += 8;

  F77I_NEXT(); on_BUILD:
    begin_build(ip);
    ip += 2;

  F77I_NEXT(); on_APPEND: {
    Array& array = mArrays[*ip];
    s::uint64_t used = array.count * array.size;
    if (array.extent - used < array.size) grow_build(ip, *ip, 1);
    ++array.count;
    ++ip;
    unsigned char* to = bytes_at(array.address) + used;
    if (array.size == 16) store_as(to + 8, *--top);
    --top;
    if (array.size == 16) store_as(to, *top);
    else store_int(to, array.size, slot_int(*top));
  }

  F77I_NEXT(); on_APPEND_S:
    top -= 2;
    append_text(ip, text_at(top));
    ip += 2;

  F77I_NEXT(); on_APPEND_ARRAY:
    append_array(ip);
    ip += 3;

  F77I_NEXT(); on_BUILT:
    finish_build(ip);
    ++ip;

  F77I_NEXT(); on_MARK:
    reserve_trips(ip, top - 3);
    mark_trip(ip);
    ip += 3;

  F77I_NEXT(); on_FREE_TRIP:
    free_trip(ip);
    ip += 2;

  F77I_NEXT(); on_NEXT_ELEMENTS: {
    unsigned char* cursor = storage + ip[1];
    for (s::uint32_t n = ip[2]; n > 0; --n, cursor += ElementCells::CURSOR)
      store_as(cursor, load_as<Slot>(cursor) +
                           load_as<Slot>(cursor + ElementCells::STEP));
    if (ip[3] != 0) mTemps.release(mElementTemps);
    auto left = load_as<s::uint64_t>(storage + ip[0]);
    if (left != 0) store_as(storage + ip[0], left - 1);
    ip = left != 0 or (mRows.are_open() and next_row(ip))
        ? code + ip[4] : ip + 5;
  }

  F77I_NEXT(); on_STEP: {
    unsigned char* cursor = storage + *ip++;
    store_as(cursor, load_as<Slot>(cursor) +
                         load_as<Slot>(cursor + ElementCells::STEP));
  }

  F77I_NEXT(); on_END_ELEMENTS:
    close_elements(ip);
    ip += 2;

  F77I_NEXT(); on_FLUSH:
    mFiles.flush(slot_int(*--top));

  F77I_NEXT(); on_PAUSE:
    if (not resumed({})) return stop({}, 0, false);

  F77I_NEXT(); on_PAUSE_I:
    if (not resumed(s::to_string(slot_int(*--top))))
      return stop({}, 0, false);

  F77I_NEXT(); on_PAUSE_S:
    top -= 2;
    if (not resumed(text_at(top))) return stop({}, 0, false);

  F77I_NEXT();
#pragma GCC diagnostic pop
#undef F77I_NEXT
#undef F77I_BINARY
#undef F77I_UNARY
#undef F77I_COMPLEX16
#undef F77I_COMPARE
#undef F77I_REF_LOAD
#undef F77I_REF_STORE
#undef F77I_REAL_LOOP
}

} // namespace f77i
