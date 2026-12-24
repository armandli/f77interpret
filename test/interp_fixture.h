#ifndef F77INTERPRET_TEST_INTERP_FIXTURE_H
#define F77INTERPRET_TEST_INTERP_FIXTURE_H

#include <initializer_list>
#include <list>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <chunk.h>
#include <compiler.h>
#include <config.h>
#include <disassembler.h>
#include <exception.h>
#include <lexer.h>
#include <parser.h>
#include <vm.h>

#include <parser_fixture.h>

namespace f77i::interp_test {

inline Chunk compile(const std::string& text) {
  Config config;
  Lexer lexer(config);
  std::vector<Token> tokens = lexer.tokenize(text);
  lexer.append_eof(tokens);
  std::list<std::string> texts = lexer.take_texts();
  Parser parser(tokens);
  std::unique_ptr<TransUnit> tree = parser.parse();
  return Compiler().compile(*tree);
}

struct Result {
  std::string out;
  std::string err;      // of the program
  std::string error;    // the message of a failure
  int status = 0;
};

inline Result run(
    const std::string& text,
    const std::string& input = "",
    VMOptions options = {})
{
  Result result;
  std::istringstream in(input);
  std::ostringstream out;
  std::ostringstream err;
  try {
    Chunk chunk = compile(text);
    result.status = VM(chunk, in, out, err, nullptr, options).run();
  } catch (const execution_error& e) {
    result.status = 70;
    result.error = e.what();
  } catch (const compile_error& e) {
    result.status = 1;
    result.error = e.what();
  }
  result.out = out.str();
  result.err = err.str();
  return result;
}

inline Result run(std::initializer_list<std::string> lines) {
  return run(parser_test::source(lines));
}

// the instructions, without the storage listing before them
inline std::string disassembly(std::initializer_list<std::string> lines) {
  std::ostringstream out;
  Chunk chunk = compile(parser_test::source(lines));
  Disassembler(chunk).print(out);
  return out.str().substr(out.str().find("\n000000") + 1);
}

} // namespace f77i::interp_test

#endif // F77INTERPRET_TEST_INTERP_FIXTURE_H
