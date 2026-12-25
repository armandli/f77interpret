#ifndef F77INTERPRET_INTERP_FORMAT_OUTPUT_H
#define F77INTERPRET_INTERP_FORMAT_OUTPUT_H

#include <cstddef>
#include <cstdint>

#include <bit>
#include <string_view>

#include <alias.h>
#include <arith.h>
#include <format_code.h>
#include <output_editor.h>

namespace f77i {

// Output under a format, with the bytes libgfortran writes (ADR-051). After
// each item everything up to the next data descriptor is done at once, as
// there. X, T, TL and TR only note where the next character goes, so blanks
// at the end of a record are not written. X and TR within what the record
// has already, after a move to the left, write blanks over it.
struct FormatOutput final : OutputEditor {
  void begin(RecordWriter& out, const FormatCode& code);

  void integer(s::int64_t value, s::size_t size) override;
  void logical(bool value, s::size_t size) override;
  void real(float value) override {
    real_item(static_cast<double>(value), s::bit_cast<s::uint32_t>(value), 4);
  }
  void real(double value) override {
    real_item(value, s::bit_cast<s::uint64_t>(value), 8);
  }
  void complex(Complex<float> value) override {
    real(value.re);
    real(value.im);
  }
  void complex(Complex<double> value) override {
    real(value.re);
    real(value.im);
  }
  void text(s::string_view value) override;

protected:
  // The data descriptor for the next item; nullptr after an error.
  const FormatItem* descriptor();
  // Does what stands before the next data descriptor. It stays there, or at
  // a ':', without an item.
  void advance(bool item);
  void control(const FormatItem& item);
  void next_record();
  // Does the moves noted so far; false if they leave the record. That is an
  // error when something is written: before it, an item that its descriptor
  // does not take is one.
  bool move();
  // take() after the moves
  char* place(s::size_t size);
  void wrong_item(const FormatItem& item, s::string_view type);

  void real_item(double value, s::uint64_t bits, s::size_t size);
  void put_integer(const FormatItem& item, s::int64_t value);
  // B, O and Z; Aw of a value that is no text: its bytes
  bool put_bits(const FormatItem& item, s::uint64_t bits, s::size_t size);
  void put_logical(const FormatItem& item, bool value);
  void put_text(const FormatItem& item, s::string_view value);
  void put_number(
      s::string_view digits,
      char sign,
      s::int32_t width,
      s::int32_t least);

private:
  FormatWalker mWalker;
  const FormatCode* mCode = nullptr;
  const FormatItem* mNext = nullptr;    // the data descriptor that waits for
                                        // an item
  s::size_t mTarget = 0;        // where the next character goes, if mMoved
  s::size_t mBlanks = 0;        // characters before mTarget to overwrite
  s::int32_t mScale = 0;        // k of kP
  bool mMoved = false;
  bool mPlus = false;           // SP
  bool mReverts = false;        // reversion is possible: a data descriptor
                                // was used since the last time
  bool mReverted = false;       // a record ends before the next item
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_FORMAT_OUTPUT_H
