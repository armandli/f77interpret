#include <disassembler.h>

#include <algorithm>
#include <iomanip>
#include <sstream>
#include <string>

#include <arith.h>
#include <intrinsics.h>
#include <typing.h>

namespace f77i {

namespace {

// of initial data, most values shown; most characters shown of a text
constexpr s::size_t MAX_VALUES = 8;
constexpr s::size_t MAX_TEXT = 40;

s::string real_text(double value, int digits) {
  s::ostringstream out;
  out << s::setprecision(digits) << value;
  return out.str();
}

// the value of element bytes at p as DATA would have it
s::string value_text(const InitialData& initial, const char* p) {
  auto* bytes = reinterpret_cast<const unsigned char*>(p);
  s::size_t size = initial.element;
  switch (initial.type) {
  case TY::REAL:
    return real_text(load_as<float>(bytes), 9);

  case TY::DOUBLE:
    return real_text(load_as<double>(bytes), 17);

  case TY::COMPLEX: {
    Complex<double> z{};
    if (size == 8) {
      auto single = load_as<Complex<float>>(bytes);
      z = {single.re, single.im};
    } else {
      z = load_as<Complex<double>>(bytes);
    }
    int digits = size == 8 ? 9 : 17;
    return "(" + real_text(z.re, digits) + "," + real_text(z.im, digits) +
           ")";
  }

  case TY::LOGICAL:
    return load_int(bytes, size) != 0 ? ".TRUE." : ".FALSE.";

  case TY::CHARACTER:
    if (size > MAX_TEXT)
      return "'" + s::string(p, MAX_TEXT) + "'... (" + s::to_string(size) +
             " characters)";
    return "'" + s::string(p, size) + "'";

  default:
    return s::to_string(load_int(bytes, size));
  }
}

} // namespace

s::ostream& Disassembler::print(
    s::ostream& out,
    const Chunk::Extent& from) const
{
  out << "storage " << mChunk.storage_size << " bytes, stack "
      << mChunk.stack_size << " slots\n";
  for (s::size_t i = from.variables; i < mChunk.variables.size(); ++i) {
    const Variable& v = mChunk.variables[i];
    out << s::setw(8) << v.offset << "  " << v.name << " (" << v.size
        << " bytes)\n";
  }
  for (s::size_t i = from.initials; i < mChunk.initials.size(); ++i)
    print_initial(out, mChunk.initials[i]);
  for (const LabelTarget& t : mChunk.labels)
    if (t.target >= from.code)
      out << "   label " << t.label << " -> " << t.target << " @" << t.enter
          << ":" << t.exit << "\n";
  // the main program, unit 0, needs no code on entry and starts at 0
  for (s::size_t i = 1; i < mChunk.units.size(); ++i)
    if (mChunk.units[i].entry >= from.code)
      out << "    unit " << mChunk.units[i].name << " -> "
          << mChunk.units[i].entry << "\n";
  for (s::size_t i = from.functions; i < mChunk.functions.size(); ++i)
    out << "function " << mChunk.functions[i].name << " -> "
        << mChunk.functions[i].entry << "\n";
  for (s::size_t offset = from.code; offset < mChunk.code.size();)
    offset = print_instruction(out, offset);
  return out;
}

// "    data      16  5*1.5 step 8 ; A+4", or "1, 2, 3, ... (100 values)"
void Disassembler::print_initial(
    s::ostream& out,
    const InitialData& initial) const
{
  out << "    data " << s::setw(8) << initial.offset << "  ";
  if (initial.count > 1) out << initial.count << "*";
  s::size_t values = initial.size / initial.element;
  for (s::size_t i = 0; i < s::min(values, MAX_VALUES); ++i)
    out << (i > 0 ? ", " : "")
        << value_text(initial, mChunk.data.data() + initial.data +
                                   i * initial.element);
  if (values > MAX_VALUES) out << ", ... (" << values << " values)";
  if (initial.count > 1 and initial.stride != initial.size)
    out << " step " << initial.stride;
  out << " ; " << storage_name(initial.offset) << "\n";
}

s::size_t Disassembler::print_instruction(
    s::ostream& out,
    s::size_t offset) const
{
  const OpInfo& info = op_info(static_cast<Op>(mChunk.code[offset]));
  int line = mChunk.line_at(offset);
  // a new line always starts a new run at its first instruction
  bool repeated = offset > 0 and mChunk.line_at(offset - 1) == line;
  out << s::setw(6) << s::setfill('0') << offset << s::setfill(' ') << " ";
  if (repeated) out << s::setw(5) << "|";
  else out << s::setw(5) << line;
  out << "  ";
  s::size_t next = offset + mChunk.instruction_size(offset);
  if (next == offset + 1) {
    out << info.name << "\n";
    return next;
  }
  out << s::left << s::setw(12) << info.name << s::right;
  print_operands(out, offset);
  out << "\n";
  return next;
}

void Disassembler::print_operands(s::ostream& out, s::size_t offset) const {
  auto op = static_cast<Op>(mChunk.code[offset]);
  const s::uint32_t* args = &mChunk.code[offset + 1];
  auto target = [&](s::uint32_t at) { out << " -> " << at; };
  switch (op) {
  case Op::CONST_I: case Op::CONST_L:
    out << " " << slot_int(mChunk.constants[args[0]]);

  break; case Op::CONST_R4:
    out << " " << real_text(slot_r4(mChunk.constants[args[0]]), 9);

  break; case Op::CONST_R8:
    out << " " << real_text(slot_r8(mChunk.constants[args[0]]), 17);

  break; case Op::CONST_C8: {
    Complex<float> z = slot_c8(mChunk.constants[args[0]]);
    out << " (" << real_text(z.re, 9) << "," << real_text(z.im, 9) << ")";
  }

  break; case Op::CONST_S:
    out << " '" << s::string_view(mChunk.text).substr(args[0], args[1])
        << "'";

  break; case Op::LOAD_I1: case Op::LOAD_I2: case Op::LOAD_I4:
  case Op::LOAD_R4: case Op::LOAD_8: case Op::LOAD_16: case Op::STORE_1:
  case Op::STORE_2: case Op::STORE_4: case Op::STORE_8: case Op::STORE_16:
  case Op::STEP:
    out << " " << args[0] << " ; " << storage_name(args[0]);

  break; case Op::REF_S:
    out << " " << args[0] << " " << args[1] << " ; "
        << storage_name(args[0]);

  break; case Op::LOADA_I1: case Op::LOADA_I2: case Op::LOADA_I4:
  case Op::LOADA_R4: case Op::LOADA_8: case Op::LOADA_16: case Op::STOREA_1:
  case Op::STOREA_2: case Op::STOREA_4: case Op::STOREA_8:
  case Op::STOREA_16: case Op::REFA_S: case Op::REFAX_S: case Op::ARG_REF:
  case Op::LENGTH: case Op::SET_LENGTH: case Op::SET_TEXT: case Op::ALLOCATE:
  case Op::LOSE_REF:
    out << " " << args[0] << " ; " << mChunk.refs[args[0]];

  break; case Op::FORMAT:
    out << " " << args[0] << " ; "
        << s::string_view(mChunk.formats[args[0]].source).substr(0, MAX_TEXT);

  break; case Op::NATIVE:
    out << " " << args[0] << " ; " << native_name(natives()[args[0]]);

  break; case Op::BOUND:
    out << " " << args[0] << " "
        << (args[1] == BOUND_SIZE ? "size"
            : args[1] == BOUND_LOWER ? "lower"
            : args[1] == BOUND_UPPER ? "upper"
            : args[1] == BOUND_EXTENT ? "extent"
            : args[1] == BOUND_CONTIGUOUS ? "contiguous" : "one")
        << " ; " << mChunk.arrays[args[0]].name;

  break; case Op::ARG_CELL:
    out << " " << args[0] << " " << args[1] << " " << args[2] << " ; "
        << storage_name(args[0]);

  break; case Op::CALL:
    out << " " << args[0] << " " << args[1] << " ; "
        << mChunk.units[args[0]].name;

  break; case Op::CALL_REF:
    out << " " << args[0] << " " << args[1] << " ; "
        << mChunk.refs[args[0]];

  break; case Op::COPY_REF:
    out << " " << args[0] << " " << args[1] << " " << args[2] << " ; "
        << mChunk.refs[args[0]];

  break; case Op::ARG_UNIT: case Op::CLEAR:
    out << " " << args[0] << " ; " << mChunk.units[args[0]].name;

  break; case Op::CALL_FUNC: case Op::RETURN_FUNC:
    out << " " << args[0] << " ; " << mChunk.functions[args[0]].name;

  break; case Op::ELEM1: case Op::ELEM2: case Op::ELEM: case Op::OUT_ARRAY:
  case Op::IN_ARRAY:
  case Op::INTERNAL_ARRAY: case Op::FORMAT_ARRAY:
  case Op::ARG_ELEM: case Op::SHAPE: case Op::BIND: case Op::ARRAY_DATA:
  case Op::GATHER: case Op::SCATTER: case Op::BUILD: case Op::APPEND:
  case Op::APPEND_S: case Op::BUILT:
    out << " " << args[0] << " ; " << mChunk.arrays[args[0]].name;

  break; case Op::SUBSTR: case Op::ARG_SUBSTR:
    out << " " << ((args[0] & SUBSTR_FIRST) != 0 ? "first" : "") << ":"
        << ((args[0] & SUBSTR_LAST) != 0 ? "last" : "") << " ; "
        << mChunk.names[args[1]];

  break; case Op::AND: case Op::OR: case Op::JUMP: case Op::JUMP_TRUE:
  case Op::JUMP_FALSE: case Op::JUMP_FAILED: case Op::JUMP_ERROR:
  case Op::JUMP_END:
    target(args[0]);

  break; case Op::SIGN_JUMP_I: case Op::SIGN_JUMP_R4: case Op::SIGN_JUMP_R8:
    for (int i = 0; i < 3; ++i)
      target(args[i]);

  break; case Op::JUMP_TABLE:
    for (s::uint32_t i = 1; i <= args[0]; ++i)
      target(args[i]);

  break; case Op::JUMP_LABEL:
    if (args[0] == Chunk::NO_LIST) out << " any";
    else
      for (int label : mChunk.label_lists[args[0]])
        out << " " << label;
    out << " @" << args[1];

  break; case Op::DO_I: case Op::NEXT_I:
    out << " " << args[0] << " " << args[1] << " " << args[2];
    target(args[3]);
    out << " ; " << storage_name(args[0]);

  break; case Op::DO_R4: case Op::DO_R8: case Op::NEXT_I4: case Op::NEXT_R4:
  case Op::NEXT_R8:
    out << " " << args[0] << " " << args[1];
    target(args[2]);
    out << " ; " << storage_name(args[0]);

  break; case Op::FILL: case Op::END_ELEMENTS:
    out << " " << args[0] << " " << args[1] << " ; "
        << mChunk.arrays[args[0]].name;

  break; case Op::COPY:
    out << " " << args[0] << " " << args[1] << " ; "
        << mChunk.arrays[args[0]].name << " = " << mChunk.arrays[args[1]].name;

  break; case Op::ELEMENTS:
    out << " " << args[1];
    target(args[3]);
    out << " ;";
    if (args[2] != NO_ARRAY) out << " " << mChunk.arrays[args[2]].name << " =";
    for (s::uint32_t i = 4; i <= args[0]; ++i)
      out << " " << mChunk.arrays[args[i]].name;

  break; case Op::SECTION: {
    out << " " << args[0] << " " << args[1] << " (";
    s::size_t rank = mChunk.arrays[args[1]].dims.size();
    for (s::size_t i = 0; i < rank; ++i) {
      if (i > 0) out << ",";
      if ((args[2] >> i & 1) == 0) continue;
      out << ((args[3] >> i & 1) != 0 ? "first" : "") << ":"
          << ((args[4] >> i & 1) != 0 ? "last" : "")
          << ((args[5] >> i & 1) != 0 ? ":step" : "");
    }
    out << ") ; " << mChunk.arrays[args[0]].name;
  }

  break; case Op::SECTION_AT:
    out << " " << args[0] << " " << args[1] << " " << args[2] << " "
        << args[3] << " ; " << mChunk.arrays[args[0]].name;

  break; case Op::SECTION_LIST:
    out << " " << args[1] << " " << args[2] << " " << args[3] << " "
        << args[4] << " " << args[6] << " ; " << mChunk.arrays[args[1]].name
        << " :";
    for (s::uint32_t i = 7; i <= args[0]; ++i)
      out << " " << mChunk.arrays[args[i]].name;

  break; case Op::PRODUCE:
    out << " " << args[2] << " " << args[3] << " ; "
        << function_name(static_cast<IF>(args[0]));
    for (s::uint32_t i = 4; i < 8; ++i)
      out << " " << (args[i] == NO_ARRAY ? "-" : mChunk.arrays[args[i]].name);

  break; case Op::APPEND_ARRAY:
    out << " " << args[0] << " " << args[1] << " ; "
        << mChunk.arrays[args[0]].name << " += "
        << mChunk.arrays[args[1]].name;

  break; case Op::MARK:
    out << " " << args[0] << " " << args[1] << " " << args[2] << " ; "
        << storage_name(args[0]);

  break; case Op::FREE_TRIP:
    out << " " << args[0] << " " << args[1] << " ; " << storage_name(args[0]);

  break; case Op::NEXT_ELEMENTS:
    out << " " << args[0] << " " << args[1] << " " << args[2]
        << (args[3] != 0 ? " temps" : "");
    target(args[4]);

  break; case Op::IN_ITEM:
    if (args[1] == 0) out << " CHARACTER";
    else out << " " << type_text(FunType(static_cast<TY>(args[0]), args[1]));

  break; case Op::POLL:

  break; case Op::ANSWER:
    out << " " << args[0] << " " << args[1];

  break; default:
    out << " " << args[0];
  }
}

s::string Disassembler::storage_name(s::uint32_t offset) const {
  auto after = s::upper_bound(
      mChunk.variables.begin(), mChunk.variables.end(), offset,
      [](s::uint32_t at, const Variable& v) { return at < v.offset; });
  if (after == mChunk.variables.begin()) return "?";
  const Variable& v = *(after - 1);
  s::uint32_t within = offset - v.offset;
  return within == 0 ? v.name : v.name + "+" + s::to_string(within);
}

} // namespace f77i
