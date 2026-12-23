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
    // SUBROUTINE SUB1 types its own name (gfortran: "Symbol 'sub1' at (1)
    // cannot have a type"); expression_6.f also has B + .NOT. C (ADR-016)
    {"expression_1.f", {"line 4: 'SUB1' is the name of the SUBROUTINE and "
                        "cannot have a type", "unit name typed"}},
    {"expression_2.f", {"line 4: 'SUB1' is the name of the SUBROUTINE and "
                        "cannot have a type", "unit name typed"}},
    {"expression_3.f", {"line 4: 'SUB1' is the name of the SUBROUTINE and "
                        "cannot have a type", "unit name typed"}},
    {"expression_4.f", {"line 4: 'SUB1' is the name of the SUBROUTINE and "
                        "cannot have a type", "unit name typed"}},
    {"expression_5.f", {"line 4: 'SUB1' is the name of the SUBROUTINE and "
                        "cannot have a type", "unit name typed"}},
    {"expression_6.f", {"line 4: 'SUB1' is the name of the SUBROUTINE and "
                        "cannot have a type", "unit name typed"}},
    // FIB calls itself without RECURSIVE (gfortran: "Unclassifiable
    // statement", FIB is the result variable there); see the
    // fix-resource-fib kanban item
    {"fib_fun.f", {"line 11: 'FIB' cannot be called recursively from its "
                   "own unit (RECURSIVE is not supported)", "recursion"}},
    // continuation lines starting with '.' join "b" and "c" to "a" as
    // "integer*4 a b c"; gfortran accepts it: blanks are insignificant, so
    // it declares the name ABC (lexer-blank-policy, not supported)
    {"function_1.f", {"line 3: unexpected 'b'", "blank policy"}},
    {"function_2.f", {nullptr, "valid"}},
    // an include fragment: an INTERFACE block (ADR-036) without END, parsed
    // through test/include_host.f (ADR-038; gfortran accepts the host)
    {"interface_1.f", {nullptr, "include fragment", "include_host.f"}},
    // lexer errors (gfortran: unterminated constant, bad label and
    // continuation fields)
    {"invalid_1.f", {"line 1 exceeds maximum column 72", "lexer"}},
    {"invalid_2.f", {"unrecognized statement starting with 'BROUTINE'",
                     "label field"}},
    {"invalid_3.f", {"unrecognized statement starting with 'UBROUTINE'",
                     "continuation"}},
    {"invalid_4.f", {"line 3: missing END statement", "continuation"}},
    {"invalid_5.f", {"unrecognized statement starting with 'NTEGER'",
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
    // gfortran accepts it: blanks are insignificant, so int9 and the
    // continued int10 form one name (lexer-blank-policy, not supported)
    {"subroutine_4.f", {"line 3: unexpected 'int10'", "blank policy"}},
    {"subroutine_5.f", {nullptr, "valid"}},
    {"subroutine_6.f", {nullptr, "valid"}},
    // GET_PNUM is INTEGER*4 but implicitly REAL in SUB1 (gfortran: "Return
    // type mismatch of function 'get_pnum' at (1) (REAL(4)/INTEGER(4))")
    {"write_1.f", {"line 11: return type mismatch of function 'GET_PNUM': "
                   "referenced as REAL, defined as INTEGER", "global type"}},
    // gfortran: "Missing format label", then the type mismatch of
    // GET_RCODE and the undefined ERR= label 500
    {"write_2.f", {"line 7: FORMAT statement without a statement label",
                   "FORMAT label"}},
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
