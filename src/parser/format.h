#ifndef F77INTERPRET_PARSER_FORMAT_H
#define F77INTERPRET_PARSER_FORMAT_H

#include <cstddef>
#include <cstdint>

#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <alias.h>

namespace f77i {

// Kind of one format item: the F77 edit descriptors (13.5) plus the
// extensions gfortran -std=legacy accepts that an F77 program may use: B, O,
// Z, EN, ES and $.
enum class FD : s::uint8_t {
  GROUP, I, B, O, Z, F, E, EN, ES, D, G, L, A, X, T, TL, TR, SLASH, COLON,
  S, SP, SS, P, BN, BZ, DOLLAR, TEXT, HOLLERITH,
};

// One item of a format specification. Items form a flat preorder list: a
// GROUP is followed by the length items it contains, nested groups and
// their items included, so walking and destroying a deep format never
// recurses. 28 bytes.
struct FormatItem {
  s::int32_t repeat;    // r of r(...), rIw, rF.., r/; 1 when absent
  // w; n of nX; c of Tc, TLc, TRc; k of kP; -1 when absent
  s::int32_t width;
  s::int32_t digits;    // d of Fw.d, Ew.d, ..., m of Iw.m; -1 when absent
  s::int32_t exponent;  // e of Ew.dEe, Dw.dEe, Gw.dEe; -1 when absent
  // TEXT: the quoted constant, quotes included (a doubled quote stands for
  // one); HOLLERITH: the n characters after H; as an offset into the
  // specification text
  s::uint32_t offset;
  s::uint32_t length;   // TEXT, HOLLERITH: text length; GROUP: items inside
  FD kind;
};

// Where the text of a format is. A FORMAT statement has nothing after the
// last ')', other formats may. At run time libgfortran also takes a ','
// before a ')', a '$' without a ',' before it, and G0.0 and G0.dEe.
enum class FormatSource : s::uint8_t { STATEMENT, CONSTANT, RUN_TIME };

// Parses the specification at the start of text (leading blanks allowed)
// from '(' to the matching ')' into the items inside the outer parentheses.
// Blanks outside character and Hollerith text are insignificant, as in
// fixed-form gfortran. length, unless null, gets the size of the
// specification up to its ')'. The error is a message without a line number.
s::expected<s::vector<FormatItem>, s::string> parse_format(
    s::string_view text,
    FormatSource source,
    s::size_t* length = nullptr);

// Canonical spelling of items, "I5,2(F10.2,1X),'a'"; spec is the text the
// items were parsed from.
s::string format_items_text(
    s::string_view spec,
    s::span<const FormatItem> items);

} // namespace f77i

#endif // F77INTERPRET_PARSER_FORMAT_H
