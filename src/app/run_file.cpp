#include <run_file.h>

#include <unistd.h>

#include <exception>
#include <memory>

#include <ast_debug_printer.h>
#include <compiler.h>
#include <disassembler.h>
#include <exception.h>
#include <parser.h>
#include <source_file.h>
#include <vm.h>

namespace f77i {

int run_file(
    s::istream& in,
    s::ostream& out,
    s::ostream& err,
    const Config& config)
{
  try {
    // splices INCLUDE files, searched with config.include_paths
    SourceFile sf(config.source_file, config);
    Chunk chunk;
    {
      Parser parser(sf.tokens(), &sf.source_map());
      s::unique_ptr<TransUnit> tree = parser.parse();
      if (config.debug_parser) {
        ASTPrinter().print(out, tree.get());
        return 0;
      }
      chunk = Compiler(&sf.source_map()).compile(*tree);
    }
    if (config.debug_bytecode) {
      Disassembler(chunk).print(out);
      return 0;
    }
    s::vector<s::string> arguments{config.source_file};
    arguments.insert(arguments.end(), config.arguments.begin(),
                     config.arguments.end());
    VMOptions options{.arguments = s::move(arguments),
                      .trace = config.debug_trace,
                      .flush_records = isatty(STDOUT_FILENO) != 0};
    return VM(chunk, in, out, err, &sf.source_map(), s::move(options)).run();
  } catch (const execution_error& e) {
    err << config.source_file << ": runtime error: " << e.what() << "\n";
    return RUNTIME_ERROR_STATUS;
  } catch (const s::exception& e) {
    err << config.source_file << ": error: " << e.what() << "\n";
    return 1;
  }
}

} // namespace f77i
