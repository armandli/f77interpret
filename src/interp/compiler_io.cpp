#include <compiler.h>

#include <algorithm>
#include <tuple>
#include <utility>
#include <vector>

#include <io_unit.h>

// I/O statements (ADR-051, ADR-052). The unit, the variable of IOSTAT=, the
// texts of OPEN and CLOSE and a format known at run time are evaluated first
// and wait on the value stack; the opcodes that take them from there and the
// one of the statement follow each other, so a function that does I/O of its
// own cannot come between.

namespace f77i {

namespace {

s::string_view spec_name(IOS kind) {
  switch (kind) {
  case IOS::REC:  return "the REC= specifier";
  case IOS::RECL: return "the RECL= specifier";
  default:        return "this I/O specifier";
  }
}

// the specifiers of OPEN and CLOSE with a text for a value
constexpr s::pair<IOS, SP> TEXT_SPECS[] = {
  {IOS::FILE, SP::FILE},         {IOS::STATUS, SP::STATUS},
  {IOS::ACCESS, SP::ACCESS},     {IOS::FORM, SP::FORM},
  {IOS::BLANK, SP::BLANK},       {IOS::ACTION, SP::ACTION},
  {IOS::POSITION, SP::POSITION},
};

} // namespace

// READ, PRINT and WRITE under a format, PRINT and WRITE list-directed
void Compiler::io_statement(const IoStmt& node) {
  bool input = dynamic_cast<const Read*>(&node) != nullptr;
  const IoSpec* format = node.spec(IOS::FMT);
  if (format == nullptr)
    unsupported(input ? "unformatted input" : "unformatted output");
  if (input and dynamic_cast<const Star*>(format->value) != nullptr)
    unsupported("list-directed input");
  for (const IoSpec& spec : node.specs)
    if (spec.kind == IOS::REC) unsupported(spec_name(spec.kind));
  const IoSpec* unit = node.spec(IOS::UNIT);
  const ASTNode* target = unit != nullptr ? unit->value : nullptr;
  bool unit_waits = io_unit(target, input ? 5 : 6);
  bool iostat_waits = push_iostat(node);
  io_format(node, *format);
  if (iostat_waits) emit_iostat(node);
  if (unit_waits)
    emit(type_of(target).type == TY::CHARACTER ? Op::INTERNAL : Op::UNIT);
  else if (target != nullptr and is_array(target))
    emit(Op::INTERNAL_ARRAY, {array_index(*target)});
  emit(input ? Op::IN_BEGIN : Op::OUT_BEGIN, {handled_errors(node)});
  free_temps();
  push_stmt(SK::IO_END, &node);
  push_stmt(SK::ITEMS, &node, &node.items);
}

// OPEN, CLOSE, REWIND, BACKSPACE and ENDFILE
void Compiler::file_statement(const IoStmt& node, Op op) {
  const ASTNode* unit = node.spec(IOS::UNIT)->value;
  if (node.spec(IOS::RECL) != nullptr) unsupported(spec_name(IOS::RECL));
  require(unit, {TY::INTEGER}, "UNIT");
  compile_as(unit, FunType(TY::INTEGER, 8));
  bool iostat_waits = push_iostat(node);
  s::vector<SP> texts;
  for (auto [kind, spec] : TEXT_SPECS)
    if (const IoSpec* text = node.spec(kind)) {
      Operand value = compile_expr(text->value);
      if (value.kind == OK::CONSTANT) check_spec(kind, value.value);
      texts.push_back(spec);
    }
  while (not texts.empty()) {
    emit(Op::SPEC, {static_cast<s::uint32_t>(texts.back())});
    texts.pop_back();
  }
  if (iostat_waits) emit_iostat(node);
  emit(Op::UNIT);
  emit(op, {handled_errors(node)});
  free_temps();
  error_jumps(node);
}

// What is not supported yet is found before the program runs, if it is there
// in a constant.
void Compiler::check_spec(IOS kind, const Constant& value) const {
  s::string text = constant_text(value);
  text.resize(text.find_last_not_of(' ') + 1);
  if (kind == IOS::ACCESS and same_name(text, "DIRECT"))
    unsupported("direct access");
  if (kind == IOS::FORM and same_name(text, "UNFORMATTED"))
    unsupported("unformatted I/O");
}

s::uint32_t Compiler::handled_errors(const IoStmt& node) {
  return (node.spec(IOS::IOSTAT) != nullptr ? HANDLE_ALL : 0) |
         (node.spec(IOS::ERR) != nullptr ? HANDLE_ERRORS : 0) |
         (node.spec(IOS::END) != nullptr ? HANDLE_END : 0);
}

// Leaves the variable of IOSTAT= on the value stack, if there is one.
bool Compiler::push_iostat(const IoStmt& node) {
  const IoSpec* iostat = node.spec(IOS::IOSTAT);
  if (iostat == nullptr) return false;
  compile_ref(iostat->value);
  return true;
}

void Compiler::emit_iostat(const IoStmt& node) {
  emit(Op::IOSTAT, {static_cast<s::uint32_t>(
      type_of(node.spec(IOS::IOSTAT)->value).size)});
}

// Leaves the number of a unit other than the standard one, which * means, or
// the text of an internal file that is no array, on the value stack. Returns
// whether it left one.
bool Compiler::io_unit(const ASTNode* unit, int standard) {
  if (unit == nullptr or dynamic_cast<const Star*>(unit) != nullptr)
    return false;
  if (type_of(unit).type == TY::CHARACTER) {
    if (is_array(unit)) return false;
    compile_expr(unit);
    return true;
  }
  require(unit, {TY::INTEGER}, "UNIT");
  Operand number = compile_as(unit, FunType(TY::INTEGER, 8));
  if (number.kind != OK::CONSTANT or number.value.integer != standard)
    return true;
  drop(number);
  return false;
}

// Names the format to the statement; none is list-directed output.
void Compiler::io_format(const IoStmt& node, const IoSpec& spec) {
  const ASTNode* value = spec.value;
  if (dynamic_cast<const Star*>(value) != nullptr) return;
  if (node.format != nullptr) {
    emit(Op::FORMAT, {static_cast<s::uint32_t>(mChunk.formats.size())});
    mChunk.formats.emplace_back(node.format->text, node.format->items);
    return;
  }
  if (value == nullptr) return emit(Op::FORMAT, {format_index(spec.target)});
  if (is_array(value))
    return emit(Op::FORMAT_ARRAY,
                {array_index(*value), mChunk.format_sites++});
  FunType type = type_of(value);
  if (type.type == TY::CHARACTER) {
    compile_expr(value);
    return emit(Op::FORMAT_TEXT, {mChunk.format_sites++});
  }
  if (dynamic_cast<const Indexing*>(value) != nullptr) {
    compile_ref(value);
    return emit(Op::FORMAT_REF, {mChunk.format_sites++});
  }
  require(value, {TY::INTEGER}, "a format");
  compile_expr(value);
  mUnit.assigned_formats = true;
  emit(Op::FORMAT_LABEL, {static_cast<s::uint32_t>(mUnit.index)});
}

// Leaves the Ref of a variable or array element on the value stack.
void Compiler::compile_ref(const ASTNode* variable) {
  s::size_t base = mTasks.size();
  push_task(EK::ARGUMENT, variable);
  run_tasks(base);
}

s::uint32_t Compiler::array_index(const ASTNode& array) {
  auto& var = static_cast<const Var&>(array);
  s::uint32_t index = cell(var.name, var.rtype).array;
  if (mChunk.arrays[index].open)
    error("the assumed-size array " + quoted(var.name) +
          " needs subscripts here");
  return index;
}

// The FORMAT statement may follow: resolve_formats fills the format in.
s::uint32_t Compiler::format_index(int label) {
  auto [it, inserted] = mUnit.formats.try_emplace(
      label, static_cast<s::uint32_t>(mChunk.formats.size()));
  if (inserted) mChunk.formats.emplace_back();
  return it->second;
}

void Compiler::resolve_formats() {
  if (mUnit.assigned_formats)
    for (int label : mUnit.assigned_labels)
      if (mUnit.format_nodes.contains(label))
        mChunk.format_labels.push_back(
            FormatLabel{label, static_cast<s::uint32_t>(mUnit.index),
                        format_index(label)});
  for (auto [label, index] : mUnit.formats) {
    const Format& node = *mUnit.format_nodes.at(label);
    mChunk.formats[index] = FormatCode(node.text, node.items);
  }
}

void Compiler::io_end(const IoStmt& node) {
  emit(dynamic_cast<const Read*>(&node) != nullptr ? Op::IN_END
                                                   : Op::OUT_END);
  error_jumps(node);
}

void Compiler::error_jumps(const IoStmt& node) {
  if (const IoSpec* err = node.spec(IOS::ERR)) {
    append_word(static_cast<s::uint32_t>(Op::JUMP_ERROR));
    jump_to(err->target);
  }
  if (const IoSpec* end = node.spec(IOS::END)) {
    append_word(static_cast<s::uint32_t>(Op::JUMP_END));
    jump_to(end->target);
  }
}

void Compiler::io_item(const IoStmt& node, const ASTNode* item) {
  if (auto* implied = dynamic_cast<const ImpliedDo*>(item)) {
    open_do(implied->variable, implied->first, implied->last, implied->step,
            nullptr, kInvalidLabel);
    // after a handled error the loop ends, as in gfortran
    s::size_t failed = handled_errors(node) != 0 ? emit_jump(Op::JUMP_FAILED)
                                                 : 0;
    push_stmt(SK::IMPLIED_END, implied, nullptr, failed);
    push_stmt(SK::ITEMS, &node, &implied->items);
    return;
  }
  if (dynamic_cast<const Read*>(&node) != nullptr) return input_item(item);
  output_item(item);
}

void Compiler::input_item(const ASTNode* item) {
  if (is_array(item)) {
    auto& var = static_cast<const Var&>(*item);
    emit(Op::IN_ARRAY, {cell(var.name, var.rtype).array});
    return;
  }
  FunType type = type_of(item);
  check_type(type);
  compile_ref(item);
  emit(Op::IN_ITEM,
       {static_cast<s::uint32_t>(type.type),
        type.type == TY::CHARACTER ? 0
                                   : static_cast<s::uint32_t>(type.size)});
  free_temps();
}

void Compiler::output_item(const ASTNode* item) {
  if (is_array(item)) {
    auto& var = static_cast<const Var&>(*item);
    emit(Op::OUT_ARRAY, {cell(var.name, var.rtype).array});
    return;
  }
  Operand value = compile_expr(item);
  check_type(value.type);
  auto size = static_cast<s::uint32_t>(value.type.size);
  switch (value.type.type) {
  case TY::INTEGER:
    emit(Op::OUT_I, {size});

  break; case TY::LOGICAL:
    emit(Op::OUT_L, {size});

  break; case TY::REAL:
    emit(Op::OUT_R4);

  break; case TY::DOUBLE:
    emit(Op::OUT_R8);

  break; case TY::COMPLEX:
    emit(size == 8 ? Op::OUT_C8 : Op::OUT_C16);

  break; default:
    if (value.hollerith) pad_hollerith(value);
    emit(Op::OUT_S);
  }
  free_temps();
}

} // namespace f77i
