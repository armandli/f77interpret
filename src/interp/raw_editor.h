#ifndef F77INTERPRET_INTERP_RAW_EDITOR_H
#define F77INTERPRET_INTERP_RAW_EDITOR_H

#include <cstddef>
#include <cstdint>

#include <string_view>

#include <alias.h>
#include <arith.h>
#include <fun_type.h>
#include <input_editor.h>
#include <io_unit.h>
#include <output_editor.h>

namespace f77i {

// Unformatted output (ADR-053): the bytes of the items as they are in memory.
struct RawOutput final : OutputEditor {
  // no record after an error at the start of the statement
  void begin(RawRecord* record) {
    mRecord = record;
    clear_error();
  }
  void bytes(const void* from, s::size_t size) {
    if (failed() or mRecord->write(static_cast<const char*>(from), size))
      return;
    fail(mRecord->status());
  }

  // the kinds that INTEGER and LOGICAL have are little-endian parts of value
  void integer(s::int64_t value, s::size_t size) override {
    bytes(&value, size);
  }
  void logical(bool value, s::size_t size) override {
    integer(value ? 1 : 0, size);
  }
  void real(float value) override { bytes(&value, sizeof value); }
  void real(double value) override { bytes(&value, sizeof value); }
  void complex(Complex<float> value) override { bytes(&value, sizeof value); }
  void complex(Complex<double> value) override {
    bytes(&value, sizeof value);
  }
  void text(s::string_view value) override {
    bytes(value.data(), value.size());
  }

private:
  RawRecord* mRecord = nullptr;
};

struct RawInput final : InputEditor {
  void begin(RawRecord* record) {
    mRecord = record;
    clear_error();
  }
  void item(TY, s::size_t size, unsigned char* to) override {
    if (failed() or mRecord->read(reinterpret_cast<char*>(to), size)) return;
    fail(mRecord->status());
  }
  void finish() override {
    if (not failed() and not mRecord->finish_read()) fail(mRecord->status());
  }

private:
  RawRecord* mRecord = nullptr;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_RAW_EDITOR_H
