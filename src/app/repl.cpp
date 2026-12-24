#include <repl.h>

#include <cctype>

#include <exception>
#include <string>
#include <vector>

#include <ast_debug_printer.h>
#include <interactive_source_file.h>
#include <parser.h>
#include <token_debug_printer.h>

namespace f77i {

s::string repl_line(s::string_view line) {
  // fixed-form column 6 as in a file: blank columns 1-5 and any character
  // but a blank there (a zero marks an initial line), or tab format, a TAB
  // in columns 1-6 after blanks and a nonzero digit (ADR-007, as
  // Lexer::label_tab_pos): the line is kept as typed
  if (line.size() > 5 and line.substr(0, 5) == "     " and line[5] != ' ' and
      line[5] != '\t')
    return s::string(line);
  // a label in columns 1-5 and the zero of an initial line in column 6 (no
  // statement starts with a digit), and a '*' comment line; a 'C' in
  // column 1 starts a statement here (C = 1), not a comment
  if (line.size() > 5 and line[5] == '0' and
      line.substr(0, 5).find_first_not_of(" 0123456789") ==
          s::string_view::npos)
    return s::string(line);
  if (not line.empty() and line[0] == '*') return s::string(line);
  s::size_t tab = line.find_first_not_of(' ');
  if (tab != s::string_view::npos and tab < 6 and line[tab] == '\t' and
      tab + 1 < line.size() and line[tab + 1] >= '1' and line[tab + 1] <= '9')
    return s::string(line);
  s::size_t start = line.find_first_not_of(" \t");
  if (start == s::string_view::npos) return "      ";
  s::size_t end = start;
  while (end < line.size() and end - start < 6 and
         s::isdigit(static_cast<unsigned char>(line[end])))
    ++end;
  s::size_t digits = end - start;
  bool label = digits > 0 and digits <= 5 and
               (end == line.size() or line[end] == ' ' or line[end] == '\t');
  if (not label) return "      " + s::string(line.substr(start));
  s::size_t rest = line.find_first_not_of(" \t", end);
  return s::string(5 - digits, ' ') + s::string(line.substr(start, digits)) +
         " " + (rest == s::string_view::npos ? s::string()
                                             : s::string(line.substr(rest)));
}

int run_repl(
    s::istream& in,
    s::ostream& out,
    s::ostream& err,
    const Config& config)
{
  InteractiveSourceFile isf(config);
  Parser parser(isf.tokens());
  TokenDebugPrinter token_printer;
  ASTPrinter ast_printer;
  s::string line;
  // blank lines stay in the text so that error lines are input lines
  s::string block;
  bool statements = false;
  auto flush = [&]() {
    if (not statements) return;
    statements = false;
    s::size_t first = isf.tokens().size();
    try {
      isf.append(block);
      block.clear();
      const s::vector<Token>& tokens = isf.tokens();
      if (config.debug_tokenizer)
        for (s::size_t i = first; i < tokens.size(); ++i)
          token_printer.print(out, tokens[i]);
      if (config.debug_parser)
        for (const ASTNode* node : parser.parse_block(first))
          ast_printer.print(out, node);
    } catch (const s::exception& e) {
      block.clear();
      err << "error: " << e.what() << "\n";
    }
    // TODO: pass isf and config to interpreter
  };
  while (true) {
    out << "      " << s::flush;
    if (not s::getline(in, line)) {
      flush();
      break;
    }
    // a CRLF line ends a block when blank, as an LF one (ADR-040)
    s::erase(line, '\r');
    if (line.find_first_not_of(" \t") == s::string::npos) {
      block += "\n";
      flush();
    } else {
      block += repl_line(line) + "\n";
      statements = true;
    }
  }
  return 0;
}

} // namespace f77i
