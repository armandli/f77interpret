#ifndef F77INTERPRET_LEXER_LEXER_H
#define F77INTERPRET_LEXER_LEXER_H

#include <cstddef>
#include <list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <alias.h>
#include <config.h>
#include <source_map.h>
#include <token.h>

namespace f77i {

// A character, Hollerith or BOZ constant still open at the end of a line:
// the next continuation line goes on with it, as if the line were padded
// with blanks to SCMaxCol (ADR-039; a BOZ constant ignores the blanks and
// is not padded, ADR-041).
struct OpenLiteral {
  s::string text;            // the constant so far, padded (not in FORMAT)
  s::size_t shown = 0;       // bytes of text from its first line (messages)
  s::size_t left = 0;        // HOLLERITH: characters still to take
  TT        type = TT::UNKNOWN; // CHR_LITERAL, HOLLERITH, BOZ_LITERAL
  int       lno = 0;
  int       llno = 0;
  char      delim = '\'';    // CHR_LITERAL in a FORMAT, BOZ: its quote
  bool      format = false;  // inside a FORMAT specification
};

// A FORMAT specification read across lines (ADR-010, ADR-043): its paren
// depth, 0 before the opening '(' and -1 after the matching ')', and a
// Hollerith count whose digits, blanks between them insignificant, may go
// on on the next line (FORMAT (1 0HABCDEFGHIJ)).
struct FormatScan {
  s::size_t count = 0;      // the count read so far
  int       depth = 0;
  bool      counting = false; // count digits read, an H may follow
  bool      after_name = false; // last character a letter, digit or '.':
                                // a digit there is no count (I5 2HAB)
};

// The code field of the statement being read with its blanks removed, as
// F77 3.1.6 makes them insignificant (ADR-043): text holds the code, a
// blank standing for the next of lits (character, Hollerith and BOZ
// constants and FORMAT_SPEC text, kept as written); lnos holds the
// physical line of each character of text.
struct Squeezed {
  s::string        text;
  s::vector<Token> lits;
  s::vector<int>   lnos;
  s::size_t        placed = 0;        // lits with their blank in text
  int              llno = 0;
  // line of the first quote when the statement starts like a Hollerith
  // STOP or PAUSE code (STOP 2HA'), else -1; decided at its end
  int              stop_quote_lno = -1;
  bool             unit_start = true; // a typed FUNCTION header may follow
  bool             quote_seen = false;
  bool             stop_quote_inside = false; // among the Hollerith chars
};

struct Lexer {
  // map, when given, names included files in error messages
  explicit Lexer(const Config& conf, const SourceMap* map = nullptr)
      : mConf(conf), mMap(map), mTexts() {}
  // unit_start false: the first statement is no typed FUNCTION header (a
  // REPL block of main program statements, ADR-037)
  s::vector<Token> tokenize(
      s::string_view source_code, int start_lno = 0, bool unit_start = true);
  s::optional<s::string> include_name(s::string_view line) const;
  int count_lines(s::string_view source_code) const;
  int count_logical_lines(s::string_view source_code) const;
  void append_eof(s::vector<Token>& tokens) const;
  // The text of tokens that are not a view of the source (constants
  // continued or padded to SCMaxCol, ADR-039); keep it as long as the
  // tokens. The list's nodes, and so the views, survive a splice.
  s::list<s::string> take_texts() { return s::move(mTexts); }

protected:
  bool isCommentLine(s::string_view line) const;
  bool is_blank_line(s::string_view line) const;
  bool stray_comment(s::string_view line) const;
  bool isContinuationLine(s::string_view line) const;
  s::size_t label_tab_pos(s::string_view line) const;
  s::size_t squeeze(
      Squeezed& st, s::string_view code, int lno, OpenLiteral& open);
  s::size_t start_hollerith(
      Squeezed& st,
      s::string_view code,
      s::size_t h,
      s::size_t digits,
      OpenLiteral& open);
  s::size_t start_boz(
      Squeezed& st, s::string_view code, s::size_t q, OpenLiteral& open);
  void flush(s::vector<Token>& tokens, Squeezed& st);
  void scan(
      s::vector<Token>& tokens,
      const Squeezed& st,
      s::string_view text,
      s::size_t from,
      bool int_only) const;
  void split_statement(
      s::vector<Token>& tokens,
      s::size_t first,
      const Squeezed& st,
      s::string_view text) const;
  s::size_t split_keywords(
      s::vector<Token>& tokens,
      s::size_t first,
      const Squeezed& st,
      s::string_view text) const;
  void split_type(
      s::vector<Token>& tokens,
      s::size_t first,
      const Squeezed& st,
      s::string_view text) const;
  void split(
      s::vector<Token>& tokens,
      s::size_t at,
      s::size_t length,
      TT type,
      const Squeezed& st,
      s::string_view text,
      bool int_only = false) const;
  void rescan(
      s::vector<Token>& tokens,
      s::size_t at,
      const Squeezed& st,
      s::string_view text) const;
  void split_stop_code(
      s::vector<Token>& tokens,
      s::size_t at,
      const Squeezed& st,
      s::string_view text) const;
  FormatScan tokenize_format_spec(
      s::vector<Token>& tokens,
      s::string_view code,
      s::size_t i,
      FormatScan fs,
      int lno,
      int llno,
      OpenLiteral& open);
  s::size_t resume_literal(
      s::vector<Token>& tokens, s::string_view code, OpenLiteral& open);
  void close_literal(s::vector<Token>& tokens, OpenLiteral& open);
  void check_boz(s::string_view text, int lno) const;
  void note_stop_quote(Squeezed& st, s::string_view code, s::size_t i,
                       int lno) const;
  void check_stop_code(const Squeezed& st, const OpenLiteral& open) const;
  void check_postfix_boz(const Squeezed& st, s::string_view code,
                         s::size_t i, int lno) const;
  s::size_t padding(s::string_view code) const;
  s::string_view keep(s::string text) {
    mTexts.push_back(s::move(text));
    return mTexts.back();
  }
  void emit(s::vector<Token>& tokens, OpenLiteral& open) {
    tokens.push_back(Token{open.type, open.lno, open.llno,
                           keep(s::move(open.text))});
    open = OpenLiteral();
  }
  s::size_t tryParseComplexLiteral(
      s::string_view code, s::size_t i) const;
  s::size_t tryParseSignedNumber(
      s::string_view code, s::size_t i) const;
  TT parseDotToken(
      s::size_t& out_end, s::string_view code, s::size_t i) const;
  // the 1-based line, as in the parser's messages (ADR-013)
  s::string where(int lno) const {
    return mMap != nullptr ? mMap->where(lno)
                           : "line " + s::to_string(lno + 1);
  }
  s::string line_msg(int lno, const s::string& msg) const {
    return where(lno) + ": " + msg;
  }

private:
  Config             mConf;
  const SourceMap*   mMap;
  s::list<s::string> mTexts;
};

} // namespace f77i

#endif // F77INTERPRET_LEXER_LEXER_H
