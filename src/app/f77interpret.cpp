#include <iostream>
#include <fstream>
#include <boost/program_options.hpp>
#include <alias.h>
#include <config.h>
#include <source_file.h>
#include <repl.h>
#include <ast_debug_printer.h>
#include <parser.h>

namespace po = boost::program_options;

int main(int argc, char* argv[]) {
  po::options_description desc("Usage: f77interpret [options] [file]");
  desc.add_options()
    ("help,h", "show help message")
    ("include-path,I",
      po::value<s::vector<s::string>>()->composing(),
      "include search path (may be specified multiple times)")
    ("file", po::value<s::string>(), "FORTRAN 77 source file to interpret")
    ("codepoint",
      po::value<s::string>()->default_value("ASCII"),
      "character encoding: ASCII (default), UTF8, CODEPAGE")
    ("debug-tokenizer", "tokenize input and print tokens (REPL mode only)")
    ("debug-parser",
      "parse the file, or each REPL block, and print the AST");

  po::positional_options_description pos;
  pos.add("file", 1);

  po::variables_map vm;
  po::store(
    po::command_line_parser(argc, argv)
      .options(desc)
      .positional(pos)
      .run(),
    vm);
  po::notify(vm);

  if (vm.count("help")) {
    s::cout << desc << "\n";
    return 0;
  }

  f77i::Config config;
  if (vm.count("include-path")) {
    config.include_paths = vm["include-path"].as<s::vector<s::string>>();
  }
  if (vm.count("file")) {
    config.source_file = vm["file"].as<s::string>();
  }
  {
    s::string cp = vm["codepoint"].as<s::string>();
    if (cp == "UTF8") {
      config.codepoint = f77i::Codepoint::UTF8;
    } else if (cp == "CODEPAGE") {
      config.codepoint = f77i::Codepoint::CODEPAGE;
    } else if (cp == "ASCII") {
      config.codepoint = f77i::Codepoint::ASCII;
    } else {
      s::cerr << "error: unknown codepoint '" << cp
        << "' (valid: ASCII, UTF8, CODEPAGE)\n";
      return 1;
    }
  }
  if (vm.count("debug-tokenizer")) {
    config.debug_tokenizer = true;
  }
  if (vm.count("debug-parser")) {
    config.debug_parser = true;
  }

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
