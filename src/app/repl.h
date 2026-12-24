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

// Interactive mode: reads lines from in until end of input; a blank line
// ends a block. Prints the prompt and, with config.debug_tokenizer, each
// block's tokens to out; with config.debug_parser it parses each block as
// part of one session (Parser::parse_block) and prints the AST of its new
// nodes, or the error to err, discarding the block. Returns the exit
// status.
int run_repl(s::istream& in, s::ostream& out, s::ostream& err,
             const Config& config);

} // namespace f77i

#endif // F77INTERPRET_APP_REPL_H
