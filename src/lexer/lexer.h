#ifndef F77INTERPRET_LEXER_LEXER_H
#define F77INTERPRET_LEXER_LEXER_H

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <alias.h>
#include <config.h>
#include <source_map.h>
#include <token.h>

namespace f77i {

struct Lexer {
  // map, when given, names included files in error messages
  explicit Lexer(const Config& conf, const SourceMap* map = nullptr)
      : mConf(conf), mMap(map) {}
  s::vector<Token> tokenize(s::string_view source_code, int start_lno = 0);
  s::optional<s::string> include_name(s::string_view line) const;
  int count_lines(s::string_view source_code) const;
  int count_logical_lines(s::string_view source_code) const;
  void append_eof(s::vector<Token>& tokens) const;

protected:
  bool isCommentLine(s::string_view line) const;
  bool isContinuationLine(s::string_view line) const;
  s::size_t label_tab_pos(s::string_view line) const;
  s::size_t tokenizeCode(
      s::vector<Token>& tokens,
      s::string_view code,
      int lno,
      int llno) const;
  int tokenize_format_spec(
      s::vector<Token>& tokens,
      s::string_view code,
      s::size_t i,
      int depth,
      int lno,
      int llno) const;
  s::size_t tryParseComplexLiteral(
      s::string_view code, s::size_t i) const;
  s::size_t tryParseSignedNumber(
      s::string_view code, s::size_t i) const;
  TT parseDotToken(
      s::size_t& out_end, s::string_view code, s::size_t i) const;
  // still 0-based in the main file (lexer-line-numbers)
  s::string where(int lno) const {
    return mMap != nullptr ? mMap->where(lno, 0)
                           : "line " + s::to_string(lno);
  }
  s::string line_msg(int lno, const s::string& msg) const {
    return where(lno) + ": " + msg;
  }

private:
  Config           mConf;
  const SourceMap* mMap;
};

} // namespace f77i

#endif // F77INTERPRET_LEXER_LEXER_H
