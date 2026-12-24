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

  // Where 0-based physical line lno of the text came from: "line N" in the
  // main file, "path line N" in an included one, N 1-based (ADR-042).
  s::string where(int lno) const {
    if (lno < 0 or static_cast<s::size_t>(lno) >= lines.size())
      return "line " + s::to_string(lno + 1);
    return where(lines[static_cast<s::size_t>(lno)]);
  }
  s::string where(LineOrigin origin) const {
    if (origin.file == 0) return "line " + s::to_string(origin.line);
    return files[origin.file] + " line " + s::to_string(origin.line);
  }
};

// Where 1-based physical line line came from; map may be nullptr.
inline s::string line_text(const SourceMap* map, int line) {
  return map != nullptr ? map->where(line - 1) : "line " + s::to_string(line);
}

} // namespace f77i

#endif // F77INTERPRET_LEXER_SOURCE_MAP_H
