#include <exception>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include <unistd.h>

#include <gtest/gtest.h>

#include <ast.h>
#include <ast_debug_printer.h>
#include <config.h>
#include <lexer.h>
#include <parser.h>
#include <source_file.h>

// INCLUDE lines (ADR-038). Search order and messages follow gfortran
// -std=legacy -fsyntax-only: the main file's directory, then each -I path.

namespace f77i {

namespace fs = std::filesystem;

namespace {

struct Outcome {
  std::string ast;
  std::string error;
};

} // namespace

struct IncludeTest : ::testing::Test {
protected:
  void SetUp() override {
    mDir = fs::temp_directory_path() /
           (std::string("f77i_include_") +
            ::testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(mDir);
    fs::create_directories(mDir);
  }
  void TearDown() override { fs::remove_all(mDir); }

  // Writes lines, each prefixed with the 6 blank columns, to dir/name.
  fs::path write(const std::string& name,
                 std::initializer_list<std::string> lines) {
    fs::path path = mDir / name;
    fs::create_directories(path.parent_path());
    std::ofstream out(path);
    for (const std::string& line : lines)
      out << "      " << line << "\n";
    return path;
  }
  Outcome parse(const fs::path& main) {
    Outcome outcome;
    try {
      SourceFile sf(main, mConfig);
      Parser parser(sf.tokens(), &sf.source_map());
      std::unique_ptr<TransUnit> tree = parser.parse();
      std::ostringstream out;
      ASTPrinter().print(out, tree.get());
      outcome.ast = out.str();
    } catch (const std::exception& e) {
      outcome.error = e.what();
    }
    return outcome;
  }
  static bool has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
  }
  static std::string decl(const std::string& name) {
    return "Decl { type=INTEGER, name=\"" + name + "\" }";
  }

  fs::path mDir;
  Config   mConfig;
};

TEST_F(IncludeTest, SplicesTheIncludedLines) {
  write("k.inc", {"INTEGER K", "PARAMETER (K = 3)"});
  Outcome r = parse(write("main.f", {"PROGRAM P", "INCLUDE 'k.inc'",
                                     "X = K", "END"}));
  EXPECT_EQ(r.error, "");
  EXPECT_TRUE(has(r.ast, decl("K"))) << r.ast;
  EXPECT_TRUE(has(r.ast, "Param")) << r.ast;
}

// keyword case and blanks, either quote, a trailing '!' comment
TEST_F(IncludeTest, IncludeLineForms) {
  write("k.inc", {"INTEGER K"});
  for (const char* line : {"include \"k.inc\"", "IN CLUDE 'k.inc'",
                           "INCLUDE'k.inc'", "INCLUDE 'k.inc' ! decls"}) {
    Outcome r = parse(write("main.f", {"PROGRAM P", line, "END"}));
    EXPECT_EQ(r.error, "") << line;
    EXPECT_TRUE(has(r.ast, decl("K"))) << line;
  }
}

// gfortran: "Unclassifiable statement" for each; the line is not an
// INCLUDE line and reaches the parser
TEST_F(IncludeTest, NotIncludeLines) {
  write("k.inc", {"INTEGER K"});
  EXPECT_EQ(parse(write("a.f", {"PROGRAM P", "INCLUDE 'k.inc' X", "END"}))
                .error, "line 2: unsupported statement 'INCLUDE'");
  EXPECT_EQ(parse(write("b.f", {"PROGRAM P", "INCLUDE 'k''.inc'", "END"}))
                .error, "line 2: unsupported statement 'INCLUDE'");
  std::ofstream(mDir / "c.f") << "      PROGRAM P\n   10 INCLUDE 'k.inc'\n"
                                 "      END\n";
  EXPECT_EQ(parse(mDir / "c.f").error,
            "line 2: unsupported statement 'INCLUDE'");
}

TEST_F(IncludeTest, LexerIncludeName) {
  Lexer lexer(mConfig);
  EXPECT_EQ(lexer.include_name("      INCLUDE 'a b.f'"), "a b.f");
  EXPECT_EQ(lexer.include_name(" include \"x\" !"), "x");
  EXPECT_EQ(lexer.include_name("\tINCLUDE 'x'"), "x");
  EXPECT_EQ(lexer.include_name("      INCLUDE ''"), "");
  EXPECT_EQ(lexer.include_name("C     INCLUDE 'x'"), std::nullopt);
  EXPECT_EQ(lexer.include_name("      INCLUDE = 1"), std::nullopt);
  EXPECT_EQ(lexer.include_name("      INCLUDE 'x"), std::nullopt);
  // past column 72
  EXPECT_EQ(lexer.include_name(std::string(60, ' ') + "INCLUDE 'abc'"),
            std::nullopt);
  // a CRLF line (ADR-040)
  EXPECT_EQ(lexer.include_name("      INCLUDE 'x'\r"), "x");
}

// the included text is fixed form of its own: a continuation line after
// the INCLUDE line continues the included file's last line (gfortran)
TEST_F(IncludeTest, ContinuationAfterTheIncludeLine) {
  write("k.inc", {"INTEGER K"});
  std::ofstream(mDir / "main.f") << "      PROGRAM P\n      INCLUDE 'k.inc'\n"
                                    "     +, L\n      END\n";
  Outcome r = parse(mDir / "main.f");
  EXPECT_EQ(r.error, "");
  EXPECT_TRUE(has(r.ast, decl("L"))) << r.ast;
}

// a nested INCLUDE searches the main file's directory, not the including
// file's (gfortran)
TEST_F(IncludeTest, NestedIncludeSearchesTheMainDirectory) {
  write("sub/b.inc", {"INCLUDE 'a.inc'", "INTEGER B"});
  write("sub/a.inc", {"INTEGER NEXT"});
  write("a.inc", {"INTEGER TOP"});
  Outcome r = parse(write("main.f", {"PROGRAM P", "INCLUDE 'sub/b.inc'",
                                     "END"}));
  EXPECT_EQ(r.error, "");
  EXPECT_TRUE(has(r.ast, decl("TOP"))) << r.ast;
  EXPECT_TRUE(has(r.ast, decl("B"))) << r.ast;
  EXPECT_FALSE(has(r.ast, decl("NEXT"))) << r.ast;
}

TEST_F(IncludeTest, SearchesIncludePathsInOrder) {
  write("d1/a.inc", {"INTEGER ONE"});
  write("d2/a.inc", {"INTEGER TWO"});
  write("d2/b.inc", {"INTEGER B"});
  fs::path main = write("src/main.f", {"PROGRAM P", "INCLUDE 'a.inc'",
                                       "INCLUDE 'b.inc'", "END"});
  mConfig.include_paths = {(mDir / "d1").string(), (mDir / "d2").string()};
  Outcome r = parse(main);
  EXPECT_EQ(r.error, "");
  EXPECT_TRUE(has(r.ast, decl("ONE"))) << r.ast;
  EXPECT_FALSE(has(r.ast, decl("TWO"))) << r.ast;
  EXPECT_TRUE(has(r.ast, decl("B"))) << r.ast;
}

// the main file's directory comes before the -I paths
TEST_F(IncludeTest, MainDirectoryBeforeIncludePaths) {
  write("d1/a.inc", {"INTEGER ONE"});
  write("src/a.inc", {"INTEGER HERE"});
  fs::path main = write("src/main.f", {"PROGRAM P", "INCLUDE 'a.inc'",
                                       "END"});
  mConfig.include_paths = {(mDir / "d1").string()};
  Outcome r = parse(main);
  EXPECT_TRUE(has(r.ast, decl("HERE"))) << r.ast;
  EXPECT_FALSE(has(r.ast, decl("ONE"))) << r.ast;
}

TEST_F(IncludeTest, AbsoluteName) {
  fs::path inc = write("d1/a.inc", {"INTEGER ONE"});
  // a tab-format line, as the path may pass column 72
  std::ofstream(mDir / "main.f") << "      PROGRAM P\n\tINCLUDE '"
                                 << inc.string() << "'\n      END\n";
  Outcome r = parse(mDir / "main.f");
  EXPECT_TRUE(has(r.ast, decl("ONE"))) << r.error;
}

// gfortran: "Cannot open included file 'nope.f'"
TEST_F(IncludeTest, MissingFile) {
  EXPECT_EQ(parse(write("main.f", {"PROGRAM P", "INCLUDE 'nope.f'", "END"}))
                .error, "line 2: cannot open included file 'nope.f'");
  EXPECT_EQ(parse(write("e.f", {"PROGRAM P", "INCLUDE ''", "END"})).error,
            "line 2: cannot open included file ''");
  // a directory is not a file
  write("dir/x.inc", {"INTEGER X"});
  EXPECT_EQ(parse(write("d.f", {"PROGRAM P", "INCLUDE 'dir'", "END"})).error,
            "line 2: cannot open included file 'dir'");
  // the location is the INCLUDE line in the included file
  fs::path b = write("b.inc", {"INTEGER B", "INCLUDE 'gone.inc'"});
  EXPECT_EQ(parse(write("n.f", {"PROGRAM P", "INCLUDE 'b.inc'", "END"}))
                .error, b.string() + " line 2: cannot open included file "
                        "'gone.inc'");
}

// gfortran: "Cannot open included file 'noperm.inc'"
TEST_F(IncludeTest, UnreadableFile) {
  if (::geteuid() == 0) GTEST_SKIP() << "root reads any file";
  fs::path inc = write("noperm.inc", {"INTEGER K"});
  fs::permissions(inc, fs::perms::none);
  EXPECT_EQ(parse(write("main.f", {"PROGRAM P", "INCLUDE 'noperm.inc'",
                                   "END"})).error,
            "line 2: cannot open included file 'noperm.inc'");
  fs::permissions(inc, fs::perms::owner_all);
}

// a file included several times is one SourceMap entry
TEST_F(IncludeTest, SourceMapListsEachFileOnce) {
  write("k.inc", {"X = 1"});
  fs::path main = write("main.f", {"PROGRAM P", "INCLUDE 'k.inc'",
                                   "INCLUDE 'k.inc'", "END"});
  SourceFile sf(main, mConfig);
  const SourceMap& map = sf.source_map();
  ASSERT_EQ(map.files.size(), 2u);
  EXPECT_EQ(map.files[1], (mDir / "k.inc").string());
  ASSERT_EQ(map.lines.size(), 4u);
  EXPECT_EQ(map.lines[1].file, 1u);
  EXPECT_EQ(map.lines[2].file, 1u);
  EXPECT_EQ(map.lines[3].line, 4u);
}

// gfortran: "File 'r.inc' is being included recursively"
TEST_F(IncludeTest, RecursiveInclude) {
  fs::path self = write("r.inc", {"INCLUDE 'r.inc'"});
  EXPECT_EQ(parse(write("main.f", {"PROGRAM P", "INCLUDE 'r.inc'", "END"}))
                .error, self.string() + " line 1: file 'r.inc' is included "
                        "recursively");
  write("r1.inc", {"INTEGER A", "INCLUDE 'r2.inc'"});
  fs::path r2 = write("r2.inc", {"INCLUDE 'r1.inc'"});
  EXPECT_EQ(parse(write("ind.f", {"PROGRAM P", "INCLUDE 'r1.inc'", "END"}))
                .error, r2.string() + " line 1: file 'r1.inc' is included "
                        "recursively");
  // the main file including itself
  EXPECT_EQ(parse(write("me.f", {"PROGRAM P", "INCLUDE 'me.f'", "END"}))
                .error, "line 2: file 'me.f' is included recursively");
  // the same file twice, not nested, is no recursion
  write("k.inc", {"X = 1"});
  EXPECT_EQ(parse(write("twice.f", {"PROGRAM P", "INCLUDE 'k.inc'",
                                    "INCLUDE 'k.inc'", "END"})).error, "");
}

// errors in included lines name the file and its own line; main-file lines
// after an INCLUDE keep their own numbers
TEST_F(IncludeTest, ErrorLocations) {
  fs::path e = write("e.inc", {"INTEGER K", "K = ("});
  EXPECT_EQ(parse(write("a.f", {"PROGRAM P", "INCLUDE 'e.inc'", "END"}))
                .error, e.string() + " line 2: unexpected end of statement");
  write("k.inc", {"INTEGER K", "INTEGER L"});
  EXPECT_EQ(parse(write("b.f", {"PROGRAM P", "INCLUDE 'k.inc'", "X = (",
                                "END"})).error,
            "line 3: unexpected end of statement");
  // lexer errors: 1-based in an included file
  fs::path lx = write("lx.inc", {"INTEGER K", "X = 'abc"});
  EXPECT_EQ(parse(write("c.f", {"PROGRAM P", "INCLUDE 'lx.inc'", "END"}))
                .error, lx.string() + " line 2: unterminated character "
                        "constant");
  // a line in a message names its file too
  std::ofstream(mDir / "l.inc") << "   10 CONTINUE\n";
  std::ofstream(mDir / "d.f") << "      PROGRAM P\n      INCLUDE 'l.inc'\n"
                                 "   10 CONTINUE\n      END\n";
  EXPECT_EQ(parse(mDir / "d.f").error,
            "line 3: duplicate statement label 10 (first at " +
            (mDir / "l.inc").string() + " line 1)");
}

// CRLF files read as LF ones, INCLUDE lines and included files too; a CR
// anywhere is dropped and takes no column (gfortran, ADR-040)
TEST_F(IncludeTest, CrlfSources) {
  std::ofstream(mDir / "k.inc", std::ios::binary)
      << "      INTEGER K\r\n      K = 1\r\n";
  std::ofstream(mDir / "a.f", std::ios::binary)
      << "      PROGRAM P\r\n      INCLUDE 'k.inc'\r\n"
         "      I = 1 \r+ 2\r\n"
         "      PRINT *, 'A\r\n     $B'\r\n"
         "      J = 1" << std::string(59, ' ') << "\r+2\r\n"
         "      END\r\n";
  Outcome r = parse(mDir / "a.f");
  EXPECT_EQ(r.error, "");
  EXPECT_TRUE(has(r.ast, decl("K"))) << r.ast;
  EXPECT_TRUE(has(r.ast, "'A" + std::string(55, ' ') + "B'")) << r.ast;
  std::ofstream(mDir / "b.f", std::ios::binary)
      << "      PROGRAM P\r\n      X = 'abc\r\n      END\r\n";
  EXPECT_EQ(parse(mDir / "b.f").error,
            "line 2: unterminated character constant");
}

// resource/interface_1.f is an include fragment: an INTERFACE block
// without END (gfortran accepts the host program)
TEST_F(IncludeTest, InterfaceFragmentFromAHostProgram) {
  fs::path host = write("host.f", {"PROGRAM HOST", "INCLUDE 'interface_1.f'",
                                   "INTEGER K", "K = DOC(3) + 1", "END"});
  mConfig.include_paths = {F77I_RESOURCE_DIR};
  Outcome r = parse(host);
  EXPECT_EQ(r.error, "");
  EXPECT_TRUE(has(r.ast, "Interface")) << r.ast;
  EXPECT_TRUE(has(r.ast, "Call { name=\"DOC\", rtype=INTEGER }")) << r.ast;
}

// INCLUDE files are spliced with a stack, not a recursion per nested file
// (ADR-045): a chain of files, each including the next, crashed at about
// 5000 files in an ASan build and 10000 in Debug; gfortran accepts 20000.
TEST_F(IncludeTest, DeepIncludeChain) {
  const int n = 6000;
  for (int i = 0; i + 1 < n; ++i)
    write("i" + std::to_string(i) + ".inc",
          {"I" + std::to_string(i) + " = " + std::to_string(i),
           "INCLUDE 'i" + std::to_string(i + 1) + ".inc'"});
  auto end_chain = [&](const std::string& line) {
    return write("i" + std::to_string(n - 1) + ".inc", {"K = 1", line});
  };
  fs::path main = write("main.f", {"PROGRAM P", "INCLUDE 'i0.inc'",
                                   "J = 1", "END"});
  std::string last = end_chain("K = 2").string();
  SourceFile sf(main, mConfig);
  const SourceMap& map = sf.source_map();
  ASSERT_EQ(map.files.size(), n + 1u);
  // INCLUDE lines are replaced: one line per file, two in the last
  ASSERT_EQ(map.lines.size(), n + 4u);
  EXPECT_EQ(map.where(n), last + " line 1");
  // the main file's lines after the chain keep their numbers
  EXPECT_EQ(map.where(n + 2), "line 3");
  std::unique_ptr<TransUnit> tree = Parser(sf.tokens(), &map).parse();
  EXPECT_EQ(dynamic_cast<const Prog*>(tree->units.at(0))->body.stmts.size(),
            n + 2u);
  // the recursion check still sees every file of the chain (each parse
  // of the chain costs about 0.5 s of file system calls in Debug)
  end_chain("INCLUDE 'i3000.inc'");
  EXPECT_EQ(parse(main).error,
            last + " line 2: file 'i3000.inc' is included recursively");
}

} // namespace f77i
