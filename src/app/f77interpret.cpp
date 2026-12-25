#include <unistd.h>
#include <iostream>
#include <fstream>
#include <map>
#include <CLI/CLI.hpp>
#include <alias.h>
#include <config.h>
#include <descriptor_input.h>
#include <repl.h>
#include <run_file.h>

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
  app.add_flag("--debug-bytecode", config.debug_bytecode,
      "compile the file and print its bytecode without running it");
  app.add_flag("--debug-trace", config.debug_trace,
      "print the value stack and each instruction to stderr while the file "
      "runs");

  CLI11_PARSE(app, argc, argv);
  config.codepoint = CODEPOINTS.at(codepoint);

  // A file is never followed by the REPL: it runs as a program, whose
  // STOP code is the exit status (ADR-044).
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
    f77i::DescriptorInput buffer(STDIN_FILENO);
    s::istream in(&buffer);
    return f77i::run_file(in, s::cout, s::cerr, config);
  }
  if (config.debug_bytecode or config.debug_trace) {
    s::cerr << "error: --debug-bytecode and --debug-trace need a source "
            << "file\n";
    return 1;
  }

  // Interactive mode
  return f77i::run_repl(s::cin, s::cout, s::cerr, config);
}
