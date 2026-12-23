#ifndef F77INTERPRET_LEXER_SOURCE_MAP_H
#define F77INTERPRET_LEXER_SOURCE_MAP_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <alias.h>

namespace f77i {

struct LineOrigin {
  s::uint32_t file;  // index into SourceMap::files, 0 the main file
  s::uint32_t line;  // 1-based line in that file
};

// Where each physical line of a SourceFile's text came from once its
// INCLUDE lines are spliced in (ADR-038): messages about an included line
// name that file and its own line.
struct SourceMap {
  s::vector<s::string>  files;  // paths as opened, files[0] the main file
  s::vector<LineOrigin> lines;  // by 0-based physical line of the text

  // "line N" for a line of the main file, "path line N" for an included
  // one. The lexer's main-file messages are still 0-based
  // (lexer-line-numbers) and pass main_base 0.
  s::string where(int lno, int main_base = 1) const {
    if (lno < 0 or static_cast<s::size_t>(lno) >= lines.size())
      return "line " + s::to_string(lno + main_base);
    return where(lines[static_cast<s::size_t>(lno)], main_base);
  }
  s::string where(LineOrigin origin, int main_base = 1) const {
    if (origin.file == 0)
      return "line " +
             s::to_string(static_cast<int>(origin.line) - 1 + main_base);
    return files[origin.file] + " line " + s::to_string(origin.line);
  }
};

} // namespace f77i

#endif // F77INTERPRET_LEXER_SOURCE_MAP_H
