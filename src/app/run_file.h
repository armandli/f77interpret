#ifndef F77INTERPRET_APP_RUN_FILE_H
#define F77INTERPRET_APP_RUN_FILE_H

#include <istream>
#include <ostream>

#include <alias.h>
#include <config.h>

namespace f77i {

// Exit status of a run-time error (EX_SOFTWARE of sysexits.h); errors found
// before the program runs give 1.
constexpr int RUNTIME_ERROR_STATUS = 70;

// Parses, compiles and runs config.source_file, or prints its AST or
// bytecode with config.debug_parser or config.debug_bytecode. Errors go to
// err as "<file>: error: line N: ..." and "<file>: runtime error: line N:
// ...". Returns the exit status, for a program that runs its STOP code's.
int run_file(
    s::istream& in,
    s::ostream& out,
    s::ostream& err,
    const Config& config);

} // namespace f77i

#endif // F77INTERPRET_APP_RUN_FILE_H
