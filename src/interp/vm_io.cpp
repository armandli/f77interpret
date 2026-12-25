#include <vm.h>

#include <algorithm>

#include <arith.h>
#include <parser_util.h>

// Output statements (ADR-051).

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

void VM::begin_output(const s::uint32_t* ip, s::uint32_t handled) {
  if (mOpen == mStatements.size())
    mStatements.push_back(s::make_unique<OutputStatement>());
  mOutput = mStatements[mOpen++].get();
  OutputStatement& statement = *mOutput;
  const OutputControl control = s::exchange(mControl, OutputControl{});
  statement.iostat = control.iostat;
  statement.iostat_size = control.iostat_size;
  statement.handled = handled;
  if (control.iostat != nullptr)
    store_int(control.iostat, control.iostat_size, 0);
  bool internal = control.file != nullptr;
  bool recursive = not internal and mStdout.is_busy();
  statement.uses_unit = not internal and not recursive;
  RecordWriter* out = &statement.internal;
  if (internal) {
    statement.internal.open(control.file, control.record, control.records);
  } else if (not recursive) {
    mStdout.open(control.format == nullptr);
    out = &mStdout;
  }
  if (recursive or control.format == nullptr) {
    statement.editor = &statement.list;
    statement.list.begin(*out);
  } else {
    statement.editor = &statement.format;
    statement.format.begin(*out, *control.format);
  }
  if (recursive)
    statement.editor->fail(
        IoError::RECURSIVE, "recursive I/O: a function in the list of an "
        "output statement writes output");
  check_output(ip);
}

void VM::end_output(const s::uint32_t* ip) {
  OutputEditor& editor = *mOutput->editor;
  // a statement writes a record even without items
  if (not editor.failed() and not mOutput->uses_unit and
      mOutput->internal.lacks_record(0)) {
    editor.fail_file();
    output_failed(ip);
  }
  mOutputFailed = static_cast<int>(editor.error()) > 0;
  if (editor.failed()) {
    if (mOutput->uses_unit) mStdout.leave();
  } else if (mOutput->uses_unit) {
    mStdout.end_statement();
  } else {
    mOutput->internal.end_statement();
  }
  --mOpen;
  mOutput = mOpen == 0 ? nullptr : mStatements[mOpen - 1].get();
}

void VM::output_failed(const s::uint32_t* ip) const {
  const OutputEditor& editor = *mOutput->editor;
  auto error = static_cast<int>(editor.error());
  bool handled = (mOutput->handled & HANDLE_ALL) != 0 or
                 ((mOutput->handled & HANDLE_ERRORS) != 0 and error > 0);
  if (not handled) fail(ip, editor.message());
  if (mOutput->iostat != nullptr)
    store_int(mOutput->iostat, mOutput->iostat_size, error);
}

void VM::output_array(const s::uint32_t* ip, s::uint32_t index) {
  const Array& array = mArrays[index];
  s::size_t size = array.size;
  if (size != 0 and array.count > array.extent / size) bad_element(ip, index);
  auto* p = reinterpret_cast<const unsigned char*>(
      static_cast<s::uintptr_t>(array.address));
  OutputEditor& out = *mOutput->editor;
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

} // namespace f77i
