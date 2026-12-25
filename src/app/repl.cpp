#include <repl.h>

#include <unistd.h>

#include <cctype>

#include <exception>
#include <optional>
#include <string>
#include <vector>

#include <ast_debug_printer.h>
#include <compiler.h>
#include <disassembler.h>
#include <exception.h>
#include <interactive_source_file.h>
#include <parser.h>
#include <run_file.h>
#include <token_debug_printer.h>
#include <vm.h>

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

namespace {

// One session: its text, main program, units and storage from block to block
// (ADR-057).
struct Session {
  Session(
      s::istream& in,
      s::ostream& out,
      s::ostream& err,
      const Config& config)
    : mConfig(config),
      mOut(out),
      mErr(err),
      mSource(config),
      mParser(mSource.tokens()),
      mCompiler(),
      mVM(mCompiler.chunk(), in, out, err, nullptr,
          VMOptions{.arguments = {"f77interpret"},
                    .trace = config.debug_trace,
                    .flush_records = isatty(STDOUT_FILENO) != 0,
                    .session = true})
  {
    mCompiler.begin_session(mVM.reserve_storage());
  }

  // Up to the end of input or of the program; the exit status.
  int run();

private:
  // Takes a block; the exit status if the program ends.
  s::optional<int> take(s::string_view block);
  // Compiles and runs what was parsed.
  s::optional<int> execute(const s::vector<const ASTNode*>& nodes);
  int finish(int status);

  const Config& mConfig;
  s::ostream& mOut;
  s::ostream& mErr;
  InteractiveSourceFile mSource;
  Parser mParser;
  Compiler mCompiler;
  VM mVM;
};

int Session::run() {
  s::string line;
  // blank lines stay in the text so that error lines are input lines
  s::string block;
  bool statements = false;
  bool more = true;
  while (more) {
    mOut << "      " << s::flush;
    more = mVM.next_line(line);
    // a CRLF line ends a block when blank, as an LF one (ADR-040)
    s::erase(line, '\r');
    bool blank = not more or line.find_first_not_of(" \t") == s::string::npos;
    if (more) block += blank ? "\n" : repl_line(line) + "\n";
    statements = statements or not blank;
    if (not blank or not statements) continue;
    s::optional<int> status = take(block);
    if (status) return finish(*status);
    statements = false;
    block.clear();
    mSource.skip_to(mVM.input_lines());
  }
  return finish(0);
}

s::optional<int> Session::take(s::string_view block) {
  s::size_t first = mSource.tokens().size();
  try {
    mSource.append(block);
    const s::vector<Token>& tokens = mSource.tokens();
    if (mConfig.debug_tokenizer)
      for (s::size_t i = first; i < tokens.size(); ++i)
        TokenDebugPrinter().print(mOut, tokens[i]);
    if (mConfig.debug_tokenizer and not mConfig.debug_parser)
      return s::nullopt;
    s::vector<const ASTNode*> nodes = mParser.parse_block(first);
    if (not mConfig.debug_parser) return execute(nodes);
    for (const ASTNode* node : nodes)
      ASTPrinter().print(mOut, node);
  } catch (const execution_error& e) {
    mErr << "runtime error: " << e.what() << "\n" << s::flush;
  } catch (const s::exception& e) {
    mErr << "error: " << e.what() << "\n" << s::flush;
  }
  return s::nullopt;
}

s::optional<int> Session::execute(const s::vector<const ASTNode*>& nodes) {
  if (nodes.empty()) return s::nullopt;
  const Prog& main = *mParser.session();
  const Chunk::Extent before = mCompiler.chunk().extent();
  s::optional<s::uint32_t> start;
  try {
    // a block has units or statements of the main program
    if (main.body.stmts.empty() or main.body.stmts.back() != nodes.back())
      mCompiler.define_units(nodes, main);
    else
      start = mCompiler.compile_block(main);
  } catch (...) {
    mParser.discard_block();
    throw;
  }
  if (not start) return s::nullopt;
  if (mConfig.debug_bytecode) {
    Disassembler(mCompiler.chunk()).print(mOut, before);
    return s::nullopt;
  }
  try {
    return mVM.run_block(*start);
  } catch (...) {
    mCompiler.pass_over();
    throw;
  }
}

int Session::finish(int status) {
  try {
    mVM.finish();
  } catch (const execution_error& e) {
    mErr << "runtime error: " << e.what() << "\n" << s::flush;
    return RUNTIME_ERROR_STATUS;
  }
  return status;
}

} // namespace

int run_repl(
    s::istream& in,
    s::ostream& out,
    s::ostream& err,
    const Config& config)
{
  try {
    return Session(in, out, err, config).run();
  } catch (const execution_error& e) {  // no storage
    err << "runtime error: " << e.what() << "\n";
    return RUNTIME_ERROR_STATUS;
  }
}

} // namespace f77i
