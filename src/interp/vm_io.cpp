#include <vm.h>

#include <cstring>

#include <algorithm>

#include <arith.h>
#include <parser_util.h>

// I/O statements (ADR-051 to ADR-053).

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
  set_last_error(mStatement->editor->error());
  --mOpen;
  mStatement = mOpen == 0 ? nullptr : mStatements[mOpen - 1].get();
}

IoUnit* VM::statement_unit(
    const IoControl& control,
    bool input,
    IoStatus& status)
{
  s::int64_t number = control.unit != IoControl::STANDARD ? control.unit
                                                          : input ? 5 : 6;
  IoUnit* unit = mFiles.connect(number, control.formatted, status);
  if (unit == nullptr) return nullptr;
  Transfer transfer;
  transfer.rec = control.rec;
  transfer.has_rec = control.has_rec;
  transfer.formatted = control.formatted;
  transfer.list = control.formatted and control.format == nullptr;
  if (control.format != nullptr and not control.format->error.empty())
    transfer.format_error = &control.format->error;
  bool begun = input ? unit->begin_read(transfer, status)
                     : unit->begin_write(transfer, status);
  return begun ? unit : nullptr;
}

void VM::begin_output(const s::uint32_t* ip, s::uint32_t handled) {
  const IoControl control = begin_statement(handled);
  IoStatement& statement = *mStatement;
  bool list = control.format == nullptr;
  if (not control.formatted) statement.output = &statement.raw_output;
  else if (list) statement.output = &statement.list;
  else statement.output = &statement.format;
  statement.editor = statement.output;
  RecordWriter* out = &statement.internal;
  IoStatus status;
  if (control.file != nullptr) {
    statement.internal.open(control.file, control.record, control.records,
                            control.places);
  } else {
    statement.unit = statement_unit(control, false, status);
    if (statement.unit != nullptr and control.formatted)
      out = statement.unit->writer();
  }
  // no editing without a unit, but the error is the editor's
  static const FormatCode NOTHING;
  if (not control.formatted)
    statement.raw_output.begin(status.failed() ? nullptr
                                               : statement.unit->raw());
  else if (list) statement.list.begin(*out);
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
  bool list = control.format == nullptr;
  if (not control.formatted) statement.reads = &statement.raw_input;
  else if (list) statement.reads = &statement.list_input;
  else statement.reads = &statement.input;
  statement.editor = statement.reads;
  RecordReader* in = &statement.source;
  IoStatus status;
  bool zeros = false;
  if (control.file != nullptr) {
    s::size_t content = SIZE_MAX;
    if (not list and not control.array and
        not keeps_blanks(control.format->source))
      content = s::string_view(control.file, control.record)
          .find_last_not_of(' ') + 1;
    statement.source.open(control.file, control.record, control.records,
                          control.array, content, control.places);
  } else {
    statement.unit = statement_unit(control, true, status);
    if (statement.unit != nullptr and control.formatted) {
      in = statement.unit->reader();
      zeros = statement.unit->zeros;
    }
  }
  static const FormatCode NOTHING;
  if (not control.formatted)
    statement.raw_input.begin(status.failed() ? nullptr
                                              : statement.unit->raw());
  else if (list) statement.list_input.begin(*in);
  else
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
  if ((errors.handled & taken) == 0) fail(ip, message);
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

  break; case Op::INQUIRE:
    mInquiry = mFiles.inquire(control.unit);

  break; case Op::INQUIRE_FILE:
    mInquiry = mFiles.inquire(specs[SP::FILE]);

  break; default:
    status = mFiles.endfile(control.unit);
  }
  set_last_error(status.error);
  if (errors.iostat != nullptr)
    store_int(errors.iostat, errors.iostat_size, 0);
  if (status.failed()) io_failed(ip, errors, status.error, status.message);
}

void VM::answer(
    const s::uint32_t* ip,
    Ref ref,
    AN kind,
    s::uint32_t size)
{
  if (ref.extent < (size == 0 ? ref.length : size))
    fail(ip, "a variable of INQUIRE has no storage");
  auto* to = reinterpret_cast<unsigned char*>(
      static_cast<s::uintptr_t>(ref.address));
  if (size != 0) return store_int(to, size, mInquiry.number_of(kind));
  // libgfortran leaves the variable alone
  if (kind == AN::NAME and not mInquiry.named) return;
  s::string_view text = mInquiry.text_of(kind).substr(0, ref.length);
  s::memcpy(to, text.data(), text.size());
  s::memset(to + text.size(), ' ', ref.length - text.size());
}

template <typename Work>
void VM::each_run(const Array& array, Work work) const {
  if (array.count == 0) return;
  if (not array.strided) {
    work(bytes_at(array.address),
         static_cast<s::size_t>(array.count * array.size));
    return;
  }
  // the elements along a row follow each other, or are runs themselves
  Layout at{array.address, array.dims};
  Rows rows;
  rows.open(s::span(&at, 1), array.dims, array.rank);
  bool dense = at.step == array.size;
  auto size = static_cast<s::size_t>(dense ? rows.count * array.size
                                           : array.size);
  do {
    Slot address = rows.start(at);
    for (s::uint64_t i = dense ? rows.count - 1 : 0; i < rows.count; ++i) {
      if (not work(bytes_at(address), size)) return;
      address += at.step;
    }
  } while (rows.next());
}

template <typename Work>
void VM::each_element(const Array& array, Work work) const {
  if (not array.strided) {
    unsigned char* p = bytes_at(array.address);
    for (s::uint64_t i = 0; i < array.count and work(p); ++i)
      p += array.size;
    return;
  }
  Layout at{array.address, array.dims};
  Rows rows;
  rows.open(s::span(&at, 1), array.dims, array.rank);
  do {
    Slot address = rows.start(at);
    for (s::uint64_t i = 0; i < rows.count; ++i, address += at.step)
      if (not work(bytes_at(address))) return;
  } while (rows.next());
}

void VM::output_array(const s::uint32_t* ip, s::uint32_t index) {
  const Array& array = mArrays[index];
  s::size_t size = array.size;
  check_extent(ip, index);
  if (mStatement->output == &mStatement->raw_output) {
    RawOutput& out = mStatement->raw_output;
    return each_run(array, [&](const unsigned char* bytes, s::size_t count) {
      out.bytes(bytes, count);
      return not out.failed();
    });
  }
  OutputEditor& out = *mStatement->output;
  each_element(array, [&](const unsigned char* p) {
    if (out.failed()) return false;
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
    return true;
  });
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
  check_extent(ip, index);
  TY type = mChunk.arrays[index].type.type;
  InputEditor& in = *mStatement->reads;
  if (array.list != 0) {
    // the subscripts are read before any value
    if (array.count != 0 and not in.failed())
      listed_layout(ip, index).each([&](Slot at) {
        in.item(type, size, bytes_at(at));
        return not in.failed();
      });
    return;
  }
  if (&in == &mStatement->raw_input) {
    return each_run(array, [&](unsigned char* bytes, s::size_t count) {
      in.item(type, count, bytes);
      return not in.failed();
    });
  }
  each_element(array, [&](unsigned char* p) {
    if (in.failed()) return false;
    in.item(type, size, p);
    return true;
  });
}

} // namespace f77i
