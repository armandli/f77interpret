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
// samples are the user's and are not edited: invalid ones are expected to
// be rejected, with the reason.

namespace f77i {

namespace {

struct Expected {
  const char* error;   // nullptr: the file parses; else a message substring
  const char* reason;  // why, and what gfortran reports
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
    // IF without parentheses (gfortran: "Missing '(' in IF-expression");
    // see the fix-resource-fib kanban item
    {"fib_fun.f", {"line 4: expected '(', found 'val'", "IF syntax"}},
    // a continuation line starting with '.' joins "b" to "a" (gfortran:
    // "Unexpected end of file", there is no END)
    {"function_1.f", {"line 3: unexpected 'b'", "no END, bad list"}},
    // FUNCTION SQUARE typed twice (gfortran: "already has basic type")
    {"function_2.f", {"line 4: 'SQUARE' already has a type", "typed twice"}},
    // an INTERFACE block (ADR-036) in a main program without END (gfortran:
    // "Unexpected end of file")
    {"interface_1.f", {"line 6: missing END statement", "no END"}},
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
    // FUNCTION without an argument list (gfortran then rejects IF without
    // parentheses and the undefined label 1)
    {"print_1.f", {"line 1: FUNCTION 'PRINTER' requires an argument list",
                   "header"}},
    {"subroutine_1.f", {nullptr, "valid"}},
    {"subroutine_2.f", {nullptr, "valid"}},
    {"subroutine_3.f", {nullptr, "valid"}},
    // gfortran accepts it: blanks are insignificant, so int9 and the
    // continued int10 form one name (lexer-blank-policy, not supported)
    {"subroutine_4.f", {"line 3: unexpected 'int10'", "blank policy"}},
    // gfortran: "DATA statement at (1) has more values than variables"
    {"subroutine_5.f", {"line 2: DATA statement has more values than "
                        "variables", "DATA count"}},
    // a logical IF followed by ELSE IF (gfortran: "Syntax error in ELSE IF
    // statement")
    {"subroutine_6.f", {"line 6: expected THEN, found 'RET'", "ELSE IF"}},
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
  Config config;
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
    try {
      SourceFile sf(entry.path().string(), config);
      Parser parser(sf.tokens());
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
  // write_2.f is optional (an untracked sample)
  EXPECT_GE(samples, static_cast<int>(expectations().size()) - 1);
}

} // namespace f77i
