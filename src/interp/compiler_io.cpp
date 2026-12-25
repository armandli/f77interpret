#include <compiler.h>

#include <algorithm>
#include <tuple>

// I/O statements (ADR-051). The unit, the variable of IOSTAT= and a format
// known at run time are evaluated first and wait on the value stack; the
// opcodes that take them from there and OUT_BEGIN follow each other, so a
// function that does I/O of its own cannot come between.

namespace f77i {

namespace {

s::string_view spec_name(IOS kind) {
  switch (kind) {
  case IOS::REC: return "the REC= specifier";
  case IOS::END: return "the END= specifier";
  default:       return "this I/O specifier";
  }
}

} // namespace

// PRINT and WRITE to unit 6 or an internal file
void Compiler::io_statement(const IoStmt& node) {
  const IoSpec* format = node.spec(IOS::FMT);
  if (format == nullptr) unsupported("unformatted output");
  for (const IoSpec& spec : node.specs)
    if (spec.kind != IOS::UNIT and spec.kind != IOS::FMT and
        spec.kind != IOS::IOSTAT and spec.kind != IOS::ERR)
      unsupported(spec_name(spec.kind));
  const IoSpec* unit = node.spec(IOS::UNIT);
  const ASTNode* target = unit != nullptr ? unit->value : nullptr;
  const IoSpec* iostat = node.spec(IOS::IOSTAT);
  bool unit_waits = output_unit(target);
  if (iostat != nullptr) compile_ref(iostat->value);
  output_format(node, *format);
  s::uint32_t handled = 0;
  if (iostat != nullptr) {
    emit(Op::IOSTAT,
         {static_cast<s::uint32_t>(type_of(iostat->value).size)});
    handled |= HANDLE_ALL;
  }
  if (node.spec(IOS::ERR) != nullptr) handled |= HANDLE_ERRORS;
  if (unit_waits)
    emit(type_of(target).type == TY::CHARACTER ? Op::INTERNAL : Op::UNIT);
  else if (target != nullptr and is_array(target))
    emit(Op::INTERNAL_ARRAY, {array_index(*target)});
  emit(Op::OUT_BEGIN, {handled});
  free_temps();
  push_stmt(SK::IO_END, &node);
  push_stmt(SK::ITEMS, nullptr, &node.items);
}

// Leaves the number of a unit that is not constant, or the text of an
// internal file that is no array, on the value stack. Returns whether it
// left one.
bool Compiler::output_unit(const ASTNode* unit) {
  if (unit == nullptr or dynamic_cast<const Star*>(unit) != nullptr)
    return false;
  if (type_of(unit).type == TY::CHARACTER) {
    if (is_array(unit)) return false;
    compile_expr(unit);
    return true;
  }
  require(unit, {TY::INTEGER}, "UNIT");
  Operand number = compile_as(unit, FunType(TY::INTEGER, 8));
  if (number.kind != OK::CONSTANT) return true;
  drop(number);
  if (number.value.integer != 6)
    unsupported("output to unit " +
                s::to_string(static_cast<long long>(number.value.integer)));
  return false;
}

// Names the format to OUT_BEGIN; none is list-directed output.
void Compiler::output_format(const IoStmt& node, const IoSpec& spec) {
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

void Compiler::output_end(const IoStmt& node) {
  emit(Op::OUT_END);
  const IoSpec* err = node.spec(IOS::ERR);
  if (err == nullptr) return;
  append_word(static_cast<s::uint32_t>(Op::JUMP_ERROR));
  jump_to(err->target);
}

void Compiler::output_item(const ASTNode* item) {
  if (auto* implied = dynamic_cast<const ImpliedDo*>(item)) {
    open_do(implied->variable, implied->first, implied->last, implied->step,
            nullptr, kInvalidLabel);
    push_stmt(SK::IMPLIED_END, implied);
    push_stmt(SK::ITEMS, nullptr, &implied->items);
    return;
  }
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
