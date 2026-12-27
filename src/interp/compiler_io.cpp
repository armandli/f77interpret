#include <compiler.h>

#include <algorithm>
#include <tuple>
#include <utility>
#include <vector>

#include <parser_util.h>
#include <unit_table.h>

// I/O statements (ADR-051 to ADR-053). The unit, the variable of IOSTAT=, the
// texts of OPEN and CLOSE and a format known at run time are evaluated first
// and wait on the value stack; the opcodes that take them from there and the
// one of the statement follow each other, so a function that does I/O of its
// own cannot come between.

namespace f77i {

namespace {

// the specifiers of OPEN and CLOSE with a text for a value
constexpr s::pair<IOS, SP> TEXT_SPECS[] = {
  {IOS::FILE, SP::FILE},         {IOS::STATUS, SP::STATUS},
  {IOS::ACCESS, SP::ACCESS},     {IOS::FORM, SP::FORM},
  {IOS::BLANK, SP::BLANK},       {IOS::ACTION, SP::ACTION},
  {IOS::POSITION, SP::POSITION},
};

// the specifiers of INQUIRE that it gives a value
constexpr s::pair<IOS, AN> ANSWERS[] = {
  {IOS::EXIST, AN::EXIST},           {IOS::OPENED, AN::OPENED},
  {IOS::NAMED, AN::NAMED},           {IOS::NUMBER, AN::NUMBER},
  {IOS::RECL, AN::RECL},             {IOS::NEXTREC, AN::NEXTREC},
  {IOS::NAME, AN::NAME},             {IOS::ACCESS, AN::ACCESS},
  {IOS::SEQUENTIAL, AN::SEQUENTIAL}, {IOS::DIRECT, AN::DIRECT},
  {IOS::FORM, AN::FORM},             {IOS::FORMATTED, AN::FORMATTED},
  {IOS::UNFORMATTED, AN::UNFORMATTED}, {IOS::BLANK, AN::BLANK},
  {IOS::ACTION, AN::ACTION},         {IOS::POSITION, AN::POSITION},
};

} // namespace

// READ, PRINT and WRITE
void Compiler::io_statement(const IoStmt& node) {
  bool input = dynamic_cast<const Read*>(&node) != nullptr;
  const IoSpec* format = node.spec(IOS::FMT);
  const IoSpec* rec = node.spec(IOS::REC);
  const IoSpec* unit = node.spec(IOS::UNIT);
  const ASTNode* target = unit != nullptr ? unit->value : nullptr;
  bool unit_waits = io_unit(target, input ? 5 : 6);
  if (rec != nullptr) compile_as(rec->value, FunType(TY::INTEGER, 8));
  bool iostat_waits = push_iostat(node);
  if (format != nullptr) io_format(node, *format);
  else emit(Op::UNFORMATTED);
  if (iostat_waits) emit_iostat(node);
  if (rec != nullptr) emit(Op::REC);
  if (unit_waits)
    emit(type_of(target).type == TY::CHARACTER ? Op::INTERNAL : Op::UNIT);
  else if (target != nullptr and names_array(target))
    emit(Op::INTERNAL_ARRAY, {is_section(target)
                                  ? compile_section(target, false)
                                  : array_index(*target)});
  emit(input ? Op::IN_BEGIN : Op::OUT_BEGIN, {handled_errors(node)});
  free_temps();
  push_stmt(SK::IO_END, &node);
  push_stmt(SK::ITEMS, &node, &node.items);
}

// OPEN, CLOSE, REWIND, BACKSPACE and ENDFILE
void Compiler::file_statement(const IoStmt& node, Op op) {
  const ASTNode* unit = node.spec(IOS::UNIT)->value;
  require(unit, {TY::INTEGER}, "UNIT");
  compile_as(unit, FunType(TY::INTEGER, 8));
  const IoSpec* recl = node.spec(IOS::RECL);
  if (recl != nullptr) compile_as(recl->value, FunType(TY::INTEGER, 8));
  bool iostat_waits = push_iostat(node);
  s::vector<SP> texts;
  for (auto [kind, spec] : TEXT_SPECS)
    if (const IoSpec* text = node.spec(kind)) {
      compile_expr(text->value);
      texts.push_back(spec);
    }
  while (not texts.empty()) {
    emit(Op::SPEC, {static_cast<s::uint32_t>(texts.back())});
    texts.pop_back();
  }
  if (iostat_waits) emit_iostat(node);
  if (recl != nullptr) emit(Op::RECL);
  emit(Op::UNIT);
  emit(op, {handled_errors(node)});
  free_temps();
  error_jumps(node);
}

// The variables for the results wait first, so that ANSWER finds them.
void Compiler::inquire(const IoStmt& node) {
  struct Target {
    AN kind;
    s::uint32_t size;
  };
  s::vector<Target> targets;
  for (auto [kind, answer] : ANSWERS)
    if (const IoSpec* spec = node.spec(kind)) {
      FunType type = type_of(spec->value);
      check_type(type);
      compile_ref(spec->value);
      targets.push_back(Target{answer, type.type == TY::CHARACTER
          ? 0 : static_cast<s::uint32_t>(type.size)});
    }
  bool iostat_waits = push_iostat(node);
  const IoSpec* unit = node.spec(IOS::UNIT);
  if (unit != nullptr) {
    require(unit->value, {TY::INTEGER}, "UNIT");
    compile_as(unit->value, FunType(TY::INTEGER, 8));
    emit(Op::UNIT);
  } else {
    compile_expr(node.spec(IOS::FILE)->value);
    emit(Op::SPEC, {static_cast<s::uint32_t>(SP::FILE)});
  }
  if (iostat_waits) emit_iostat(node);
  emit(unit != nullptr ? Op::INQUIRE : Op::INQUIRE_FILE,
       {handled_errors(node)});
  for (; not targets.empty(); targets.pop_back())
    emit(Op::ANSWER, {static_cast<s::uint32_t>(targets.back().kind),
                      targets.back().size});
  free_temps();
  error_jumps(node);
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
    // gfortran: "Internal unit with vector subscript at (1)"
    if (has_vectors(unit))
      error("an internal file must not have an array as a subscript");
    if (names_array(unit)) return false;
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

// Names the format to the statement; none is list-directed I/O.
void Compiler::io_format(const IoStmt& node, const IoSpec& spec) {
  const ASTNode* value = spec.value;
  if (dynamic_cast<const Star*>(value) != nullptr) return;
  if (node.format != nullptr) {
    emit(Op::FORMAT, {static_cast<s::uint32_t>(mChunk.formats.size())});
    mChunk.formats.emplace_back(node.format->text, node.format->items);
    return;
  }
  if (value == nullptr) return emit(Op::FORMAT, {format_index(spec.target)});
  FunType type = type_of(value);
  if (type.type != TY::CHARACTER and is_section(value))
    error("a format that is an array section must be CHARACTER, not " +
          type_text(type));
  if (names_array(value) or
      (type.type == TY::CHARACTER and first_array(value) != NO_ARRAY)) {
    s::size_t base = mTasks.size();
    s::uint32_t text = push_array(value, type);
    run_tasks(base);
    return emit(Op::FORMAT_ARRAY, {text, mChunk.format_sites++});
  }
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
  if (is_section(variable)) no_scalar(variable);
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
  if (inserted) {
    mChunk.formats.emplace_back();
    if (in_main()) mSession->undo.formats.push_back(label);
  }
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
  // files of others have LOGICAL values with other bits, which stay
  auto* element = dynamic_cast<const Indexing*>(item);
  bool constant = element != nullptr and element->constant;
  if (node.spec(IOS::FMT) == nullptr and is_variable_node(item) and
      not constant and not names_array(item) and
      type_of(item).type == TY::LOGICAL) {
    auto size = static_cast<s::uint32_t>(type_of(item).size);
    compile_ref(item);
    emit(Op::OUT_REF, {size});
    return free_temps();
  }
  output_item(item);
}

void Compiler::input_item(const ASTNode* item) {
  if (is_section(item)) {
    check_vector_target(item);
    emit(Op::IN_ARRAY, {compile_section(item, false)});
    return free_temps();
  }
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
  if (is_section(item)) {
    emit(Op::OUT_ARRAY, {compile_section(item, true)});
    return free_temps();
  }
  if (is_array(item)) {
    auto& var = static_cast<const Var&>(*item);
    emit(Op::OUT_ARRAY, {cell(var.name, var.rtype).array});
    return;
  }
  bool elements = first_array(item) != NO_ARRAY;
  if (elements) open_elements(Elements{.values = item});
  Operand value = elements ? finish_operand() : compile_expr(item);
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
  if (elements) end_loop();
  free_temps();
}

} // namespace f77i
