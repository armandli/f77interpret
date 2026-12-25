#ifndef F77INTERPRET_APP_REPL_H
#define F77INTERPRET_APP_REPL_H

#include <istream>
#include <ostream>
#include <string>
#include <string_view>

#include <alias.h>
#include <config.h>

namespace f77i {

// One interactive input line as a fixed-form source line: a leading
// statement label (1 to 5 digits and a blank) goes to columns 1-5, the rest
// starts in column 7. A line with blank columns 1-5 and a character other
// than a blank in column 6 (a continuation line, or with a zero an initial
// line; columns of the input line, not after the prompt) and a tab-format
// continuation line (TAB and a digit 1-9) are kept as typed.
s::string repl_line(s::string_view line);

// Interactive mode (ADR-057): reads lines from in, after a prompt on out; a
// blank line or the end of input ends a block, which is compiled and run as
// the next part of one program. The program's input is that of the REPL: a
// READ takes the lines after its block. Errors go to err as "error: line N:
// ..." for a block that is discarded and "runtime error: line N: ..." for one
// that has run so far. With a debug option a block's tokens, AST or bytecode
// go to out instead of running it. Returns the exit status, that of a STOP or
// 0 at the end of input.
int run_repl(s::istream& in, s::ostream& out, s::ostream& err,
             const Config& config);

} // namespace f77i

#endif // F77INTERPRET_APP_REPL_H
