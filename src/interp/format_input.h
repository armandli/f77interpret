#ifndef F77INTERPRET_INTERP_FORMAT_INPUT_H
#define F77INTERPRET_INTERP_FORMAT_INPUT_H

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include <alias.h>
#include <format_code.h>
#include <format_editor.h>
#include <input_editor.h>

namespace f77i {

// Input under a format, with the values libgfortran reads (ADR-052). A field
// that the record ends is blank from there on; a comma ends the field of a
// number or LOGICAL value.
struct FormatInput final : FormatEditor<InputEditor> {
  // zeros: blanks in numbers are zeros until a BN (BLANK='ZERO')
  void begin(RecordReader& in, const FormatCode& code, bool zeros);

  void item(TY type, s::size_t size, unsigned char* to) override;

protected:
  // The characters of a field, and how many blanks follow them that the
  // record or a comma cut off.
  struct Field {
    s::string_view text;
    s::size_t missing = 0;
  };

  void control(const FormatItem& item) override;
  void next_record() override;
  // Takes the next field, which a comma ends if it is that of a number or
  // LOGICAL value; false after an error.
  bool take(s::size_t width, bool number, Field& field);

  // Each reads the field of item into the size bytes at to.
  void get_real(const FormatItem& item, s::size_t size, unsigned char* to);
  // I, B, O, Z
  void get_integer(
      const FormatItem& item,
      s::size_t size,
      int base,
      unsigned char* to);
  void get_logical(const FormatItem& item, s::size_t size, unsigned char* to);
  // any type under A
  void get_text(const FormatItem& item, s::size_t size, unsigned char* to);

  // Puts the number in text into mNumber, as strtod takes it; false if it is
  // none.
  bool real_number(s::string_view text, s::int32_t digits);
  bool special_number(s::string_view text, bool negative);
  void bad_value(s::string_view text, s::string_view what);

private:
  s::string mNumber;
  s::int32_t mScale = 0;        // k of kP
  bool mZeros = false;          // BZ
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_FORMAT_INPUT_H
