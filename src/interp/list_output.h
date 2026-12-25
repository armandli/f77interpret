#ifndef F77INTERPRET_INTERP_LIST_OUTPUT_H
#define F77INTERPRET_INTERP_LIST_OUTPUT_H

#include <cstddef>
#include <cstdint>

#include <string_view>

#include <alias.h>
#include <arith.h>
#include <output_editor.h>

namespace f77i {

// List-directed output with the bytes gfortran writes (ADR-047): every item
// takes a fixed width by its type after one blank, but a character item that
// follows another has no blank before it. Records are not broken into lines
// (gfortran's default record length is 1 GiB).
struct ListOutput final : OutputEditor {
  void begin(RecordWriter& out) {
    start(out);
    mAfterText = false;
  }

  void integer(s::int64_t value, s::size_t size) override;
  void logical(bool value, s::size_t) override { item(value ? "T" : "F", 1); }
  void real(float value) override;
  void real(double value) override;
  void complex(Complex<float> value) override;
  void complex(Complex<double> value) override;
  void text(s::string_view value) override;

protected:
  void item(s::string_view value, s::size_t width);

private:
  bool mAfterText = false;   // the record's last item was a character item
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_LIST_OUTPUT_H
