#ifndef F77INTERPRET_CONFIG_H
#define F77INTERPRET_CONFIG_H

#include <string>
#include <vector>
#include <alias.h>

namespace f77i {

enum class Codepoint : int { ASCII, UTF8, CODEPAGE, };

struct Config {
  s::string source_file;
  s::vector<s::string> include_paths;
  s::vector<s::string> arguments;       // of the program, from number 1 on
  Codepoint codepoint = Codepoint::ASCII;
  int SCSrcCol = 6;   // 0-indexed start of code field (column 7 in 1-indexed)
  int SCMaxCol = 71;  // 0-indexed last valid code column inclusive (column 72 in 1-indexed)
  // false: a line's code field runs to its end, as in tab format
  // (interactive mode, ADR-037); continued constants still pad to SCMaxCol
  bool line_limit = true;
  bool debug_tokenizer = false;
  bool debug_parser = false;
  bool debug_bytecode = false;
  bool debug_trace = false;
};

} // namespace f77i

#endif // F77INTERPRET_CONFIG_H
