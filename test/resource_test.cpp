#include <exception>
#include <filesystem>
#include <map>
#include <string>

#include <gtest/gtest.h>

#include <config.h>
#include <parser.h>
#include <source_file.h>

// Every sample in resource/ against its expected outcome, which follows
// gfortran -std=legacy -fsyntax-only unless an ADR decides otherwise. The
// samples are the user's; the test only reads them. Invalid ones are
// expected to be rejected, with the reason; an include fragment is parsed
// through a host program that INCLUDEs it.

namespace f77i {

namespace {

struct Expected {
  const char* error;   // nullptr: the file parses; else a message substring
  const char* reason;  // why, and what gfortran reports
  const char* host = nullptr;  // else the host program in test/ to parse
};

const std::map<std::string, Expected>& expectations() {
  static const std::map<std::string, Expected> table = {
    // SUB1 is a FUNCTION; expression_5.f and expression_6.f combine
    // relational comparisons with .AND., .OR. and .NOT. into a LOGICAL
    // result
    {"expression_1.f", {nullptr, "valid"}},
    {"expression_2.f", {nullptr, "valid"}},
    {"expression_3.f", {nullptr, "valid"}},
    {"expression_4.f", {nullptr, "valid"}},
    {"expression_5.f", {nullptr, "valid"}},
    {"expression_6.f", {nullptr, "valid"}},
    // FIB calls itself without RECURSIVE (gfortran: "Unclassifiable
    // statement", FIB is the result variable there); see the
    // fix-resource-fib kanban item: kept invalid by decision (F77 has no
    // recursion), not fixed
    {"fib_fun.f", {"line 11: 'FIB' cannot be called recursively from its "
                   "own unit (RECURSIVE is not supported)", "recursion"}},
    // continuation lines starting with '.' join "b" and "c" to "a"; blanks
    // are insignificant, so "integer*4 a b c" declares the name ABC, as in
    // gfortran (ADR-043)
    {"function_1.f", {nullptr, "blank-insensitive names"}},
    {"function_2.f", {nullptr, "valid"}},
    // an include fragment: an INTERFACE block (ADR-036) without END, parsed
    // through test/include_host.f (ADR-038; gfortran accepts the host)
    {"interface_1.f", {nullptr, "include fragment", "include_host.f"}},
    // lexer errors (gfortran: unterminated constant, bad label and
    // continuation fields); a misplaced first statement is a continuation
    // line with no statement before it, a label field holding more than a
    // label makes a continuation line with a label (gfortran: Bad
    // continuation line, Non-numeric character in statement label)
    {"invalid_1.f", {"line 2: exceeds maximum column 72", "lexer"}},
    {"invalid_2.f", {"line 2: continuation line with a label",
                     "label field"}},
    {"invalid_3.f", {"line 2: continuation line without a statement to "
                     "continue", "continuation"}},
    {"invalid_4.f", {"line 2: continuation line with a label",
                     "continuation"}},
    {"invalid_5.f", {"line 1: continuation line with a label",
                     "continuation"}},
    // unbalanced parentheses (gfortran: "Unclassifiable statement",
    // "Expected a right parenthesis")
    {"invalid_6.f", {"line 4: unexpected ')'", "parentheses"}},
    {"invalid_7.f", {"line 4: expected ')', found end of statement",
                     "parentheses"}},
    {"invalid_8.f", {"line 4: unexpected ')'", "parentheses"}},
    {"print_1.f", {nullptr, "valid"}},
    {"subroutine_1.f", {nullptr, "valid"}},
    {"subroutine_2.f", {nullptr, "valid"}},
    {"subroutine_3.f", {nullptr, "valid"}},
    // blanks are insignificant, so int9 and the continued int10 form the
    // one name INT9INT10, as in gfortran (ADR-043)
    {"subroutine_4.f", {nullptr, "blank-insensitive names"}},
    {"subroutine_5.f", {nullptr, "valid"}},
    {"subroutine_6.f", {nullptr, "valid"}},
    // GET_PNUM and GET_UUID are declared INTEGER*4 in SUB1
    {"write_1.f", {nullptr, "valid"}},
    // FORMAT labelled 20000, ERR= branch target 500, GET_RCODE typed
    {"write_2.f", {nullptr, "valid"}},
    // complete programs, one for each part of the language; what they print
    // is what gfortran's do. storage_1.f includes storage_1.inc
    {"types_1.f", {nullptr, "valid"}},
    {"operators_1.f", {nullptr, "valid"}},
    {"control_1.f", {nullptr, "valid"}},
    {"arrays_1.f", {nullptr, "valid"}},
    {"character_1.f", {nullptr, "valid"}},
    {"procedures_1.f", {nullptr, "valid"}},
    {"storage_1.f", {nullptr, "valid"}},
    {"format_1.f", {nullptr, "valid"}},
    {"file_io_1.f", {nullptr, "valid"}},
    {"intrinsics_1.f", {nullptr, "valid"}},
    // arrays as in Fortran 90 (ADR-059 to ADR-065)
    {"extensions_1.f", {nullptr, "valid"}},
    // complete programs that combine them
    {"calculator_1.f", {nullptr, "valid"}},
    {"fft_1.f", {nullptr, "valid"}},
    {"inventory_1.f", {nullptr, "valid"}},
    {"list_1.f", {nullptr, "valid"}},
    {"matrix_1.f", {nullptr, "valid"}},
    {"ode_1.f", {nullptr, "valid"}},
    {"queens_1.f", {nullptr, "valid"}},
    {"sort_1.f", {nullptr, "valid"}},
    {"vm_1.f", {nullptr, "valid"}},
  };
  return table;
}

} // namespace

TEST(ResourceTest, EverySampleHasItsExpectedOutcome) {
  const std::filesystem::path dir = F77I_RESOURCE_DIR;
  int samples = 0;
  for (const auto& entry : std::filesystem::directory_iterator(dir)) {
    if (entry.path().extension() != ".f") continue;
    ++samples;
    std::string name = entry.path().filename().string();
    auto it = expectations().find(name);
    if (it == expectations().end()) {
      ADD_FAILURE() << name << " has no expected outcome in the table";
      continue;
    }
    const Expected& expected = it->second;
    std::string error;
    Config config;
    std::filesystem::path path = entry.path();
    if (expected.host != nullptr) {
      config.include_paths = {dir.string()};
      path = std::filesystem::path(F77I_TEST_DIR) / expected.host;
    }
    try {
      SourceFile sf(path, config);
      Parser parser(sf.tokens(), &sf.source_map());
      parser.parse();
    } catch (const std::exception& e) {
      error = e.what();
    }
    if (expected.error == nullptr) {
      EXPECT_EQ(error, "") << name << " (" << expected.reason << ")";
    } else {
      EXPECT_NE(error.find(expected.error), std::string::npos)
          << name << " (" << expected.reason << "): got \"" << error << "\"";
    }
  }
  EXPECT_EQ(samples, static_cast<int>(expectations().size()));
}

} // namespace f77i
