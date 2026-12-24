#include <cstddef>

#include <initializer_list>
#include <sstream>
#include <string>

#include <gtest/gtest.h>

#include <chunk.h>
#include <disassembler.h>
#include <exception.h>

#include <interp_fixture.h>

// The bytecode compiler and its disassembler (ADR-047).

namespace f77i {

using interp_test::compile;
using interp_test::disassembly;
using interp_test::run;
using parser_test::source;

namespace {

struct Unsupported {
  std::initializer_list<std::string> lines;
  const char* error;
};

} // namespace

TEST(Compiler, LoopWithArrayElement) {
  EXPECT_EQ(disassembly({"INTEGER A(3), I",
                         "DO 10 I = 1, 3",
                         "   10 A(I) = I*2",
                         "END"}),
            "000000     2  CONST_I      1\n"
            "000002     |  CONST_I      3\n"
            "000004     |  CONST_I      1\n"
            "000006     |  DO_I         0 8 4 -> 25 ; I\n"
            "000011     3  LOAD_I4      0 ; I\n"
            "000013     |  CONST_I      2\n"
            "000015     |  MUL_I4\n"
            "000016     |  LOAD_I4      0 ; I\n"
            "000018     |  ELEM1        0 ; A\n"
            "000020     |  STOREX_4\n"
            "000021     2  NEXT_I4      0 8 -> 11 ; I\n"
            "000025     |  HALT\n");
}

TEST(Compiler, StorageListing) {
  std::ostringstream out;
  Chunk chunk = compile(source({"DOUBLE PRECISION D(2, 0:3)",
                                "CHARACTER*3 C",
                                "C = 'x'",
                                "D(1, 0) = 1",
                                "I = 2",
                                "END"}));
  Disassembler(chunk).print(out);
  EXPECT_EQ(out.str().substr(0, out.str().find("\n0")),
            "storage 76 bytes, stack 4 slots\n"
            "       0  C (3 bytes)\n"
            "       8  D (64 bytes)\n"
            "      72  I (4 bytes)");
}

TEST(Compiler, EveryKindOfJumpHasItsTarget) {
  EXPECT_EQ(disassembly({"LOGICAL L",
                         "   10 IF (L .OR. I .GT. 2) GO TO 20",
                         "GO TO (10, 20), I",
                         "IF (X) 10, 20, 20",
                         "ASSIGN 10 TO J",
                         "GO TO J",
                         "   20 END"}),
            "000000     2  LOAD_I4      0 ; L\n"
            "000002     |  OR           -> 9\n"
            "000004     |  LOAD_I4      4 ; I\n"
            "000006     |  CONST_I      2\n"
            "000008     |  GT_I\n"
            "000009     |  JUMP_TRUE    -> 32\n"
            "000011     3  LOAD_I4      4 ; I\n"
            "000013     |  JUMP_TABLE   -> 0 -> 32\n"
            "000017     4  LOAD_R4      8 ; X\n"
            "000019     |  SIGN_JUMP_R4 -> 0 -> 32 -> 32\n"
            "000023     5  CONST_I      10\n"
            "000025     |  STORE_4      12 ; J\n"
            "000027     6  LOAD_I4      12 ; J\n"
            "000029     |  JUMP_LABEL   any @0\n"
            "000032     7  HALT\n");
}

// Constant expressions and subscripts are folded, conversions explicit.
TEST(Compiler, FoldsConstants) {
  EXPECT_EQ(disassembly({"PARAMETER (N = 3)",
                         "DOUBLE PRECISION D(N, N)",
                         "D(N, N - 1) = (N + 1)*2/3 + 1.5",
                         "IF (N .GT. 2 .AND. .TRUE.) X = 2**10",
                         "END"}),
            "000000     3  CONST_R8     3.5\n"
            "000002     |  STORE_8      40 ; D+40\n"
            "000004     4  CONST_L      1\n"
            "000006     |  JUMP_FALSE   -> 12\n"
            "000008     |  CONST_R4     1024\n"
            "000010     |  STORE_4      72 ; X\n"
            "000012     |  HALT\n");
}

// One table serves all assigned GO TOs, and one copy of a terminal
// statement all loops that share it (ADR-047).
TEST(Compiler, LabelsAndSharedTerminalsAreLinear) {
  auto assigned = [](int count) {
    std::string text;
    for (int i = 1; i <= count; ++i) {
      std::string label = std::to_string(i);
      text += "      ASSIGN " + label + " TO L\n      GO TO L\n" +
              std::string(5 - label.size(), ' ') + label + " CONTINUE\n";
    }
    return compile(text + "      END\n");
  };
  Chunk chunk = assigned(2000);
  EXPECT_EQ(chunk.labels.size(), 2000U);
  EXPECT_EQ(chunk.code.size(), 2 * assigned(1000).code.size() - 1);

  auto shared = [](int loops, int terms) {
    std::string text;
    for (int i = 0; i < loops; ++i)
      text += "      DO 10 I" + std::to_string(i) +
              " = 1, 1\n      IF (J .EQ. 1) GO TO 10\n";
    text += "   10 K = K\n";
    for (int i = 0; i < terms; ++i)
      text += "     & + 1\n";
    return compile(text + "      END\n").code.size();
  };
  // twice the loops and terms: twice the code, not four times
  EXPECT_LT(shared(400, 2000), 2 * shared(200, 1000) + 100);
}

// Lines are kept as runs: a statement adds at most one.
TEST(Compiler, LineTable) {
  Chunk chunk = compile(source({"I = 1", "J = I +\n     & 2", "K = J",
                                "END"}));
  ASSERT_EQ(chunk.lines.size(), 3U);
  EXPECT_EQ(chunk.line_at(0), 1);
  EXPECT_EQ(chunk.line_at(chunk.lines[1].start - 1), 1);
  EXPECT_EQ(chunk.line_at(chunk.lines[1].start), 2);
  EXPECT_EQ(chunk.line_at(chunk.code.size() - 1), 4);
}

TEST(Compiler, UnsupportedFeaturesAreErrorsBeforeAnythingRuns) {
  for (const Unsupported& c : std::initializer_list<Unsupported>{
           {{"PRINT *, 1", "CALL FOO", "END"},
            "line 2: the CALL statement is not supported yet"},
           {{"PRINT *, 1", "X = SQRT(2.0)", "END"},
            "line 2: a reference to the function 'SQRT' is not supported yet"},
           {{"F(X) = X + 1", "Y = F(1.0)", "END"},
            "line 2: a reference to the function 'F' is not supported yet"},
           {{"DATA I/3/", "END"},
            "line 1: initialization by DATA or in a type statement is not "
            "supported yet"},
           {{"COMMON /A/ I", "END"},
            "line 1: the COMMON statement is not supported yet"},
           {{"EQUIVALENCE (I, J)", "END"},
            "line 1: the EQUIVALENCE statement is not supported yet"},
           {{"READ *, I", "END"},
            "line 1: the READ statement is not supported yet"},
           {{"PRINT 10, I", "   10 FORMAT (I5)", "END"},
            "line 1: formatted output is not supported yet"},
           {{"WRITE (6, '(I5)') I", "END"},
            "line 1: formatted output is not supported yet"},
           {{"WRITE (6) I", "END"},
            "line 1: unformatted output is not supported yet"},
           {{"WRITE (7, *) I", "END"},
            "line 1: output to unit 7 is not supported yet"},
           {{"CHARACTER*9 C", "WRITE (C, *) I", "END"},
            "line 2: output to an internal file is not supported yet"},
           {{"WRITE (6, *, IOSTAT=I) 1", "END"},
            "line 1: the IOSTAT= specifier is not supported yet"},
           {{"OPEN (7)", "END"},
            "line 1: the OPEN statement is not supported yet"},
           {{"REAL*16 X", "X = 1", "END"},
            "line 2: the type REAL*16 is not supported yet"},
           {{"COMPLEX*32 X", "PRINT *, X", "END"},
            "line 2: the type COMPLEX*32 is not supported yet"},
           {{"IF (.FALSE.) THEN", "X = SIN(X)", "END IF", "END"},
            "line 2: a reference to the function 'SIN' is not supported yet"},
           {{"SUBROUTINE S", "END"}, "the file has no main program"}}) {
    interp_test::Result r = run(c.lines);
    EXPECT_EQ(r.error, c.error);
    EXPECT_EQ(r.status, 1);
    EXPECT_EQ(r.out, "");
  }
}

TEST(Compiler, UnusedDeclarationsAreIgnored) {
  interp_test::Result r = run({"EXTERNAL F",
                               "INTRINSIC SIN",
                               "REAL*16 Q",
                               "SAVE",
                               "G(X) = X + 1",
                               "   10 FORMAT (I5)",
                               "PRINT *, 'ok'",
                               "END",
                               "SUBROUTINE S(A)",
                               "COMMON /C/ A1",
                               "DATA B/1/",
                               "CALL T(A)",
                               "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " ok\n");
}

TEST(Compiler, EmptyArrayWithALargeExtent) {
  interp_test::Result r = run({"REAL B(0,10000000000_8)",
                               "REAL C(10000000000_8,0)",
                               "PRINT *,'X',B,C", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " X\n");
  EXPECT_EQ(run({"REAL B(0,10000000000_8)", "I=1", "B(I,1)=0", "END"}).error,
            "line 3: subscript 1 of dimension 1 of the array 'B' is outside "
            "its bounds 1:0");
  // the first dimension is wider than an INTEGER*8 holds
  EXPECT_EQ(run({"INTEGER A(-9000000000000000000_8:9000000000000000000_8,2,0)",
                 "INTEGER*8 K", "K=9000000000000000000_8", "I=1",
                 "A(K,1,I)=1", "END"}).error,
            "line 5: subscript 1 of dimension 3 of the array 'A' is outside "
            "its bounds 1:0");
}

TEST(Compiler, StorageLimit) {
  EXPECT_EQ(run({"REAL A(100000, 100000)", "A(1, 1) = 1", "END"}).error,
            "line 2: the storage of 'A' exceeds the limit of 4294967295 bytes "
            "for a program");
  EXPECT_EQ(run({"INTEGER*1 A(9999999, 9999999, 9999999, 9999999)",
                 "A(1, 1, 1, 1) = 1", "END"}).error,
            "line 2: the storage of 'A' exceeds the limit of 4294967295 bytes "
            "for a program");
  // most of it is never touched
  EXPECT_EQ(run({"INTEGER*1 A(1000000000), B(1000000000)",
                 "A(1000000000) = 5",
                 "PRINT *, A(1000000000), B(1000000000)", "END"}).out,
            "    5    0\n");
}

// Neither statements nor operators recurse (ADR-045).
TEST(Compiler, DeepNesting) {
  std::string whiles = "      N = 1\n";
  for (int i = 0; i < 50000; ++i)
    whiles += "      DO WHILE (N .GT. 0)\n";
  whiles += "      N = 0\n";
  for (int i = 0; i < 50000; ++i)
    whiles += "      END DO\n";
  EXPECT_EQ(run(whiles + "      PRINT *, N\n      END\n").out,
            "           0\n");

  std::string loops = "      N = 0\n";
  for (int i = 0; i < 5000; ++i)
    loops += "      DO I" + std::to_string(i) + " = 1, 1\n";
  loops += "      N = N + 1\n";
  for (int i = 0; i < 5000; ++i)
    loops += "      END DO\n";
  EXPECT_EQ(run(loops + "      PRINT *, N\n      END\n").out,
            "           1\n");

  std::string sum = "      N = 1\n      M = N\n";
  for (int i = 0; i < 100000; ++i)
    sum += "     & + N\n";
  EXPECT_EQ(run(sum + "      PRINT *, M\n      END\n").out,
            "      100001\n");

  std::string logical = "      LOGICAL L\n      L = N .EQ. 0\n";
  for (int i = 0; i < 100000; ++i)
    logical += "     & .AND. N .EQ. 0\n";
  EXPECT_EQ(run(logical + "      PRINT *, L\n      END\n").out, " T\n");
}

} // namespace f77i
