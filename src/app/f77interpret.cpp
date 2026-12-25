#include <unistd.h>
#include <algorithm>
#include <iostream>
#include <fstream>
#include <map>
#include <string_view>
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
      "parse the file, or each REPL block, and print the AST without running "
      "it");
  app.add_flag("--debug-bytecode", config.debug_bytecode,
      "compile the file, or each REPL block, and print its bytecode without "
      "running it");
  app.add_flag("--debug-trace", config.debug_trace,
      "print the value stack and each instruction to stderr while the program "
      "runs");
  app.footer("What follows -- are the arguments of the program (IARGC, "
             "GETARG).");

  // CLI11 has no way to leave them alone: it would take them as more files
  char** end = argv + argc;
  char** words = s::find(argv, end, s::string_view("--"));
  CLI11_PARSE(app, static_cast<int>(words - argv), argv);
  if (words != end) ++words;
  // "-- file.f a b"
  if (config.source_file.empty() and words != end)
    config.source_file = *words++;
  config.arguments.assign(words, end);
  config.codepoint = CODEPOINTS.at(codepoint);

  f77i::DescriptorInput buffer(STDIN_FILENO);
  s::istream in(&buffer);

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
    return f77i::run_file(in, s::cout, s::cerr, config);
  }
  // Interactive mode
  return f77i::run_repl(in, s::cout, s::cerr, config);
}
