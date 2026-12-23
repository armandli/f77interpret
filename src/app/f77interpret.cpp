#include <iostream>
#include <fstream>
#include <map>
#include <CLI/CLI.hpp>
#include <alias.h>
#include <config.h>
#include <source_file.h>
#include <repl.h>
#include <ast_debug_printer.h>
#include <parser.h>

int main(int argc, char* argv[]) {
  CLI::App app{"FORTRAN 77 interpreter", "f77interpret"};
  // options write straight into config, which outlives parse()
  f77i::Config config;
  s::string codepoint = "ASCII";
  const s::map<s::string, f77i::Codepoint> CODEPOINTS{
    {"ASCII", f77i::Codepoint::ASCII},
    {"UTF8", f77i::Codepoint::UTF8},
    {"CODEPAGE", f77i::Codepoint::CODEPAGE},
  };

  // one path per -I, so "-I inc file.f" leaves file.f as the source file
  app.add_option("-I,--include-path", config.include_paths,
      "include search path (may be specified multiple times)")
    ->allow_extra_args(false);
  app.add_option("file,--file", config.source_file,
      "FORTRAN 77 source file to interpret (none: interactive REPL)");
  app.add_option("--codepoint", codepoint,
      "character encoding: ASCII (default), UTF8, CODEPAGE")
    ->check(CLI::IsMember(CODEPOINTS))
    ->option_text("ASCII|UTF8|CODEPAGE");
  app.add_flag("--debug-tokenizer", config.debug_tokenizer,
      "tokenize input and print tokens (REPL mode only)");
  app.add_flag("--debug-parser", config.debug_parser,
      "parse the file, or each REPL block, and print the AST");

  CLI11_PARSE(app, argc, argv);
  config.codepoint = CODEPOINTS.at(codepoint);

  // A file is never followed by the REPL: without --debug-parser the file
  // is parsed and the run ends, so stdin is never read (ADR-044).
  if (not config.source_file.empty()) {
    if (config.debug_tokenizer) {
      s::cerr << "error: --debug-tokenizer works in REPL mode only\n";
      return 1;
    }
    s::ifstream check(config.source_file);
    if (not check.is_open()) {
      s::cerr << "error: cannot open file '" << config.source_file << "'\n";
      return 1;
    }
    check.close();
    try {
      // splices INCLUDE files, searched with config.include_paths
      f77i::SourceFile sf(config.source_file, config);
      f77i::Parser parser(sf.tokens(), &sf.source_map());
      s::unique_ptr<f77i::TransUnit> tree = parser.parse();
      if (config.debug_parser) {
        f77i::ASTPrinter().print(s::cout, tree.get());
        return 0;
      }
      // TODO: pass tree and config to the interpreter
      s::cerr << config.source_file
        << ": error: executing a program is not implemented yet"
        << " (use --debug-parser to print its AST)\n";
      return 1;
    } catch (const s::exception& e) {
      s::cerr << config.source_file << ": error: " << e.what() << "\n";
      return 1;
    }
  }

  // Interactive mode
  return f77i::run_repl(s::cin, s::cout, s::cerr, config);
}
