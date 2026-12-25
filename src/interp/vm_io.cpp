#include <vm.h>

#include <algorithm>

#include <arith.h>
#include <parser_util.h>

// I/O statements (ADR-051, ADR-052).

namespace f77i {

// The format in text. Nothing after its last parenthesis matters, so the one
// the statement at site used last is good if the text begins with it.
const FormatCode& VM::run_time_format(s::string_view text, s::uint32_t site) {
  FormatCode& format = mFormats[site];
  if (not format.is_from(text)) format = FormatCode(text);
  return format;
}

const FormatCode& VM::label_format(
    const s::uint32_t* ip,
    s::uint32_t unit,
    s::int64_t label) const
{
  for (const FormatLabel& f : mChunk.format_labels)
    if (f.unit == unit and f.label == label) return mChunk.formats[f.format];
  fail(ip, "the format variable holds " + s::to_string(label) +
       ", no label of a FORMAT statement");
}

namespace {

// Whether fields under this format see the blanks at the end of a CHARACTER
// variable or substring. libgfortran cuts them off unless the format has one
// of these, so that a sign before them has nothing after it, and a wide A
// field gives a shorter item the last characters before them.
bool keeps_blanks(s::string_view format) {
  return format.find('/') != s::string_view::npos or
         format.find("BZ") != s::string_view::npos or
         format.find("bz") != s::string_view::npos or
         format.find("Bz") != s::string_view::npos or
         format.find("bZ") != s::string_view::npos;
}

} // namespace

VM::IoControl VM::begin_statement(s::uint32_t handled) {
  if (mOpen == mStatements.size())
    mStatements.push_back(s::make_unique<IoStatement>());
  mStatement = mStatements[mOpen++].get();
  IoControl control = s::exchange(mControl, IoControl{});
  mStatement->unit = nullptr;
  mStatement->errors = control.errors;
  mStatement->errors.handled = handled;
  if (control.errors.iostat != nullptr)
    store_int(control.errors.iostat, control.errors.iostat_size, 0);
  return control;
}

void VM::end_statement() {
  mLastError = mStatement->editor->error();
  --mOpen;
  mStatement = mOpen == 0 ? nullptr : mStatements[mOpen - 1].get();
}

void VM::begin_output(const s::uint32_t* ip, s::uint32_t handled) {
  const IoControl control = begin_statement(handled);
  IoStatement& statement = *mStatement;
  bool list = control.format == nullptr;
  statement.output = list ? static_cast<OutputEditor*>(&statement.list)
                          : &statement.format;
  statement.editor = statement.output;
  RecordWriter* out = &statement.internal;
  IoStatus status;
  if (control.file != nullptr) {
    statement.internal.open(control.file, control.record, control.records);
  } else {
    IoUnit* unit = mFiles.connect(
        control.unit == IoControl::STANDARD ? 6 : control.unit, status);
    if (unit != nullptr and unit->begin_write(list, status)) {
      statement.unit = unit;
      out = &unit->writer();
    }
  }
  // no editing without a unit, but the error is the editor's
  static const FormatCode NOTHING;
  if (list) statement.list.begin(*out);
  else statement.format.begin(*out, status.failed() ? NOTHING
                                                    : *control.format);
  if (status.failed()) statement.editor->fail(s::move(status));
  check_statement(ip);
}

void VM::end_output(const s::uint32_t* ip) {
  IoStatement& statement = *mStatement;
  OutputEditor& editor = *statement.output;
  if (statement.unit != nullptr) {
    // after an error of its own the statement leaves that of the unit to the
    // next use of it
    bool written = statement.unit->end_write(editor.failed());
    if (not written and not editor.failed()) {
      editor.fail(statement.unit->take_status());
      check_statement(ip);
    }
  } else if (not editor.failed()) {
    // a statement writes a record even without items
    if (statement.internal.lacks_record(0)) {
      editor.fail_file();
      check_statement(ip);
    } else {
      statement.internal.end_statement();
    }
  }
  end_statement();
}

void VM::begin_input(const s::uint32_t* ip, s::uint32_t handled) {
  const IoControl control = begin_statement(handled);
  IoStatement& statement = *mStatement;
  statement.reads = &statement.input;
  statement.editor = statement.reads;
  RecordReader* in = &statement.source;
  IoStatus status;
  bool zeros = false;
  if (control.file != nullptr) {
    s::size_t content = SIZE_MAX;
    if (not control.array and not keeps_blanks(control.format->source))
      content = s::string_view(control.file, control.record)
          .find_last_not_of(' ') + 1;
    statement.source.open(control.file, control.record, control.records,
                          control.array, content);
  } else {
    IoUnit* unit = mFiles.connect(
        control.unit == IoControl::STANDARD ? 5 : control.unit, status);
    if (unit != nullptr and unit->begin_read(status)) {
      statement.unit = unit;
      in = &unit->reader();
      zeros = unit->zeros;
    }
  }
  static const FormatCode NOTHING;
  statement.input.begin(*in, status.failed() ? NOTHING : *control.format,
                        zeros);
  if (status.failed()) statement.editor->fail(s::move(status));
  check_statement(ip);
}

void VM::end_input(const s::uint32_t* ip) {
  InputEditor& editor = *mStatement->reads;
  if (not editor.failed()) {
    editor.finish();
    check_statement(ip);
  }
  if (mStatement->unit != nullptr) mStatement->unit->end_read(editor.error());
  end_statement();
}

void VM::io_failed(
    const s::uint32_t* ip,
    const ErrorControl& errors,
    IoError error,
    const s::string& message) const
{
  auto value = static_cast<int>(error);
  s::uint32_t taken = HANDLE_ALL;
  if (value > 0) taken |= HANDLE_ERRORS;
  if (error == IoError::END_OF_FILE) taken |= HANDLE_END;
  if (error == IoError::UNSUPPORTED or (errors.handled & taken) == 0)
    fail(ip, message);
  if (errors.iostat != nullptr)
    store_int(errors.iostat, errors.iostat_size, value);
}

void VM::file_statement(
    const s::uint32_t* ip,
    Op op,
    s::uint32_t handled)
{
  const IoControl control = s::exchange(mControl, IoControl{});
  const UnitSpecs specs = s::exchange(mSpecs, UnitSpecs{});
  ErrorControl errors = control.errors;
  errors.handled = handled;
  IoStatus status;
  switch (op) {
  case Op::OPEN:
    status = mFiles.open(control.unit, specs);

  break; case Op::CLOSE:
    status = mFiles.close(control.unit, specs);

  break; case Op::REWIND:
    status = mFiles.rewind(control.unit);

  break; case Op::BACKSPACE:
    status = mFiles.backspace(control.unit);

  break; default:
    status = mFiles.endfile(control.unit);
  }
  mLastError = status.error;
  if (errors.iostat != nullptr)
    store_int(errors.iostat, errors.iostat_size, 0);
  if (status.failed()) io_failed(ip, errors, status.error, status.message);
}

void VM::output_array(const s::uint32_t* ip, s::uint32_t index) {
  const Array& array = mArrays[index];
  s::size_t size = array.size;
  if (size != 0 and array.count > array.extent / size) bad_element(ip, index);
  auto* p = reinterpret_cast<const unsigned char*>(
      static_cast<s::uintptr_t>(array.address));
  OutputEditor& out = *mStatement->output;
  for (s::uint64_t i = 0; i < array.count and not out.failed();
       ++i, p += size) {
    switch (mChunk.arrays[index].type.type) {
    case TY::INTEGER:
      out.integer(load_int(p, size), size);

    break; case TY::LOGICAL:
      out.logical(load_int(p, size) != 0, size);

    break; case TY::REAL:
      out.real(load_as<float>(p));

    break; case TY::DOUBLE:
      out.real(load_as<double>(p));

    break; case TY::COMPLEX:
      if (size == 8) out.complex(load_as<Complex<float>>(p));
      else out.complex(load_as<Complex<double>>(p));

    break; default:
      out.text({reinterpret_cast<const char*>(p), size});
    }
  }
}

void VM::input_item(
    const s::uint32_t* ip,
    Ref ref,
    TY type,
    s::uint32_t size)
{
  if (type == TY::CHARACTER) size = ref.length;
  if (ref.extent < size) fail(ip, "an item of the input list has no storage");
  mStatement->reads->item(
      type, size, reinterpret_cast<unsigned char*>(
          static_cast<s::uintptr_t>(ref.address)));
}

void VM::input_array(const s::uint32_t* ip, s::uint32_t index) {
  const Array& array = mArrays[index];
  s::size_t size = array.size;
  if (size != 0 and array.count > array.extent / size) bad_element(ip, index);
  auto* p = reinterpret_cast<unsigned char*>(
      static_cast<s::uintptr_t>(array.address));
  TY type = mChunk.arrays[index].type.type;
  InputEditor& in = *mStatement->reads;
  for (s::uint64_t i = 0; i < array.count and not in.failed(); ++i, p += size)
    in.item(type, size, p);
}

} // namespace f77i
