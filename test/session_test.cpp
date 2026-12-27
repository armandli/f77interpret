#include <algorithm>
#include <cstddef>
#include <ctime>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <config.h>
#include <repl.h>
#include <temp_directory.h>

// Blocks of an interactive session compile and run as they come (ADR-057).
// The output of the good ones is that of gfortran for one program of them.

namespace f77i {

namespace {

struct Session {
  std::string out;      // its words, with one blank between them: the prompt
                        // is only blanks
  std::string err;
  int status;
};

std::string words(const std::string& text) {
  std::istringstream in(text);
  std::string out;
  for (std::string word; in >> word;)
    out += (out.empty() ? "" : " ") + word;
  return out;
}

Session run(const std::string& input, const Config& config = {}) {
  std::istringstream in(input);
  std::ostringstream out;
  std::ostringstream err;
  int status = run_repl(in, out, err, config);
  return Session{words(out.str()), err.str(), status};
}

// The output of a session without errors.
std::string output(const std::string& input) {
  Session s = run(input);
  EXPECT_EQ(s.err, "");
  EXPECT_EQ(s.status, 0);
  return s.out;
}

// An item of a DATA list that takes 1000 * trips steps, almost no time and no
// values, for elements of the array: a loop with trips of one without any.
std::string many_steps(int trips, const std::string& array = "R") {
  std::string items;
  for (int i = 0; i < 997; ++i)
    items += (i % 10 == 0 ? "\n     $" : "") + array + "(I),";
  return "((" + items + array + "(I), I = 1, 0), J = 1, " +
         std::to_string(trips) + ")";
}

const char* const UNDEFINED = "is not defined yet\n";

} // namespace

// ------------------------------------------------------------------
// what stays from block to block
// ------------------------------------------------------------------

TEST(SessionTest, VariablesAndDeclarationsStay) {
  EXPECT_EQ(output("INTEGER A(3), X\nCHARACTER*4 C\nPARAMETER (N = 2)\n"
                   "F(Q) = Q * N + X\n\n"
                   "DATA A /1, 2, 3/\n\n"
                   "X = 10\nC = 'ab'\n\n"
                   "A(N) = 7\n\n"
                   "PRINT *, A, C, F(1.5)\n\n"
                   "DATA K, Z /4, 1.5/\nPRINT *, K, Z\n\n"
                   "PRINT *, F(F(1.0)), K\n"),
            "1 7 3 ab 13.0000000 4 1.50000000 34.0000000 4");
}

TEST(SessionTest, ArraySections) {
  Session s = run("      INTEGER A(5)\n      A(1:5:2) = 3\n\n"
                  "      A(1:3) = A(1:4)\n\n"
                  "      I = 9\n      PRINT *, A(1:I)\n\n"
                  "      A(5:1:-1) = A(:) * 2 + 1\n\n"
                  "      SUBROUTINE S(X)\n      INTEGER X(2)\n"
                  "      X = X + 100\n      END\n\n"
                  "      CALL S(A(2:4:2))\n      PRINT *, A(:), A(4:2:-2)\n"
                  "\n");
  EXPECT_EQ(s.out, "7 101 7 101 7 101 101");
  EXPECT_EQ(s.err,
            "error: line 4: the shapes of a section of 'A' and a section of "
            "'A' differ: 3 and 4 elements in dimension 1\n"
            "runtime error: line 7: subscript 9 of dimension 1 of the array "
            "'A' is outside its bounds 1:5\n");
}

TEST(SessionTest, VectorSubscripts) {
  Session s = run("      INTEGER A(5), IS(2)\n      F(I) = SUM(A(IS))*I\n"
                  "      A = [10,20,30,40,50]\n      IS = [2,3]\n\n"
                  "      A(IS) = A(IS([2,1]))\n      PRINT *, A(IS)\n\n"
                  "      A([9,1]) = 1\n\n"
                  "      IS = [1,5]\n      PRINT *, F(2), A(IS-IS+1)\n\n");
  EXPECT_EQ(s.out, "30 20 120.000000 10 10");
  EXPECT_EQ(s.err, "runtime error: line 9: subscript 9 of dimension 1 of the "
                   "array 'A' is outside its bounds 1:5\n");
}

// What the compiler knows of the ranks of functions is of one block: the next
// may have other nodes at the same addresses.
TEST(SessionTest, RanksOfOtherBlocks) {
  std::string text = "INTEGER A(3), IS(3)\nA = [10,20,30]\nIS = [3,1,2]\n\n";
  std::string expected;
  std::size_t errors = 0;
  for (int i = 0; i < 50; ++i) {
    text += "PRINT *, A(RESHAPE(IS,[3]))\n\nPRINT *, A(RESHAPE(IS,[3,1]))\n\n"
            "PRINT *, A(MAXLOC(RESHAPE(IS,[3]),1))\n\n";
    expected += i == 0 ? "30 10 20 10" : " 30 10 20 10";
  }
  Session s = run(text);
  EXPECT_EQ(s.out, expected);
  const std::string error = "a subscript must be a scalar or an array with one "
                            "dimension, not 2\n";
  for (std::size_t at = 0; (at = s.err.find(error, at)) != std::string::npos;
       ++at)
    ++errors;
  EXPECT_EQ(errors, 50);
}

// A loop over sections that failed leaves nothing for the next one.
TEST(SessionTest, FailedLoopOverSections) {
  Session s = run("      INTEGER A(5), B(5)\n      A = 2\n      B = 1\n"
                  "      B(3) = 0\n\n"
                  "      A(2:4) = A(1:3) / B(1:3)\n\n"
                  "      A(1:3) = A(3:5) + 1\n      PRINT *, A\n\n");
  EXPECT_EQ(s.out, "3 3 3 2 2");
  EXPECT_EQ(s.err, "runtime error: line 6: integer division by zero\n");
}

TEST(SessionTest, NothingRunsTwice) {
  EXPECT_EQ(output("I = 0\n\nI = I + 1\nPRINT *, I\n\nPRINT *, I\n"), "1 1");
}

TEST(SessionTest, FormatsStay) {
  EXPECT_EQ(output("10 FORMAT (1X, 'A', I2)\nASSIGN 10 TO M\n\n"
                   "WRITE (*, 10) 1\n\nWRITE (*, M) 2\n\n"
                   "20 FORMAT (1X, 'B', I2)\nASSIGN 20 TO M\nWRITE (*, M) 3\n"
                   "\nWRITE (*, M) 4\n"),
            "A 1 A 2 B 3 B 4");
}

// ------------------------------------------------------------------
// branches
// ------------------------------------------------------------------

// A PARAMETER array comes in one block, its uses in later ones (ADR-064).
TEST(SessionTest, ParameterArrays) {
  EXPECT_EQ(output("INTEGER NP(3)\n\nPARAMETER (NP=[4,5,6])\n\n"
                   "INTEGER NQ(NP(1)-1)\nPARAMETER (NQ=NP*2)\n\n"
                   "PRINT *, NP, NQ\nK = 2\n\nPRINT *, NP(K), NQ(K)\n\n"
                   "SUBROUTINE T(J)\nINTEGER J(3), NP(1)\n"
                   "PARAMETER (NP=77)\nJ(1) = NP(1)\nPRINT *, J\nEND\n\n"
                   "CALL T(NP)\nCALL T(NP(1:3))\n\nPRINT *, NP\n"),
            "4 5 6 8 10 12 5 10 77 5 6 77 5 6 4 5 6");
  // a block with an error leaves nothing behind
  Session s = run("INTEGER NQ(2)\nPARAMETER (NQ=[1,2])\n"
                  "PARAMETER (N=NQ(5))\n\n"
                  "INTEGER NQ(3)\nPARAMETER (NQ=[7,8,9])\n\n"
                  "PRINT *, NQ\nK = 9\n\nNQ(1) = 1\n\nPRINT *, NQ(K)\n\n"
                  "PRINT *, NQ(3)\n");
  EXPECT_EQ(s.out, "7 8 9 9");
  EXPECT_EQ(s.err,
            "error: line 3: the subscript 5 of the PARAMETER 'NQ' is outside "
            "1:2\nerror: line 11: PARAMETER 'NQ' cannot be assigned\n"
            "runtime error: line 13: subscript 9 of dimension 1 of the array "
            "'NQ' is outside its bounds 1:3\n");
  // a chain in one block, and in many
  std::string chain = "INTEGER P0(3)\nPARAMETER (P0=[1,2,3])\n";
  std::string blocks = chain;
  for (int i = 1; i < 8000; ++i) {
    std::string name = "P" + std::to_string(i);
    std::string next = "INTEGER " + name + "(3)\nPARAMETER (" + name + "=P" +
                       std::to_string(i - 1) + "+1)\n";
    chain += next;
    if (i < 300) blocks += "\n" + next;
  }
  EXPECT_EQ(output(chain + "\nPRINT *, P7999\n"), "8000 8001 8002");
  EXPECT_EQ(output(blocks + "\nPRINT *, P299\n"), "300 301 302");
}

// Execution goes on through the text of the session up to the end of the
// block with the branch.
TEST(SessionTest, GoToEarlierBlock) {
  EXPECT_EQ(output("I = 0\n\n10 I = I + 1\nPRINT *, I\n\nPRINT *, 'mid'\n\n"
                   "IF (I .LT. 3) GO TO 10\nPRINT *, 'end'\n\n"
                   "PRINT *, 'next'\n"),
            "1 mid 2 mid 3 mid end next");
}

TEST(SessionTest, AssignedGoToAcrossBlocks) {
  EXPECT_EQ(output("ASSIGN 10 TO L\nI = 0\n10 I = I + 1\nPRINT *, I\n\n"
                   "IF (I .LT. 3) GO TO L\n\n"
                   "20 IF (I .GT. 5) GO TO 30\nPRINT *, 'x'\nI = 9\n"
                   "ASSIGN 20 TO L\nGO TO L\n30 CONTINUE\n\n"
                   "PRINT *, 'end'\n"),
            "1 2 3 x end");
}

// The first assigned GO TO finds labels assigned before it, also that of a
// terminal statement in its own block.
TEST(SessionTest, AssignedLabelOfLoop) {
  EXPECT_EQ(output("ASSIGN 40 TO L\nGO TO 50\n40 PRINT *, 'forty'\nM = 1\n"
                   "50 CONTINUE\n\nIF (M .EQ. 0) GO TO L\n\n"
                   "ASSIGN 10 TO K\nDO 10 I = 1, 2\nDO 10 J = 1, 9\n"
                   "IF (J .EQ. 2) GO TO K\n10 N = N + 1\nPRINT *, N, I, J\n"),
            "forty 18 3 10");
}

TEST(SessionTest, FailedBlockIsPassedOver) {
  Session s = run("I = 0\nJ = 0\n\n10 I = I + 1\nPRINT *, I\n\n"
                  "K = 1 / J\n20 PRINT *, 'twenty'\n\n"
                  "IF (I .LT. 3) GO TO 10\n\n"
                  "IF (I .EQ. 3) THEN\nI = 9\nGO TO 20\nEND IF\n");
  EXPECT_EQ(s.out, "1 2 3 twenty");
  EXPECT_EQ(s.err, "runtime error: line 7: integer division by zero\n");
}

// ------------------------------------------------------------------
// units
// ------------------------------------------------------------------

TEST(SessionTest, UnitsKeepSavedVariables) {
  EXPECT_EQ(output("SUBROUTINE S(K)\nSAVE N\nDATA N /5/\nN = N + K\n"
                   "PRINT *, N\nEND\n\nCALL S(1)\n\nCALL S(2)\n"),
            "6 8");
}

TEST(SessionTest, UnitsDefinedLater) {
  Session s = run("CALL A\n\nSUBROUTINE A\nPRINT *, 'a'\nCALL B\nEND\n\n"
                  "I = 1\nCALL A\n\nPRINT *, I\n\n"
                  "SUBROUTINE B\nPRINT *, 'b'\nEND\n\nCALL A\n");
  EXPECT_EQ(s.out, "0 a b");
  EXPECT_EQ(s.err, std::string("error: line 1: the procedure 'A' ") +
                       UNDEFINED + "error: line 5: the procedure 'B' " +
                       UNDEFINED);
}

// Callers compiled before call the new definition: also statement functions
// and statements that a branch reaches.
TEST(SessionTest, Redefinition) {
  EXPECT_EQ(output("F(X) = G(X) + 1\n\nFUNCTION G(X)\nSAVE N\nN = N + 1\n"
                   "G = X * N\nEND\n\n"
                   "SUBROUTINE S\nPRINT *, 'S', G(2.0)\nEND\n\n"
                   "I = 0\n10 CALL S\nI = I + 1\n\n"
                   "PRINT *, F(1.0)\n\n"
                   "FUNCTION G(X)\nDIMENSION W(20)\nSAVE N\nN = N + 1\n"
                   "W(20) = -X\nG = W(20) - N\nEND\n\n"
                   "PRINT *, F(1.0)\n\nIF (I .EQ. 1) GO TO 10\n\nCALL S\n"),
            "S 2.00000000 3.00000000 -1.00000000 "
            "S -4.00000000 -3.00000000 -4.00000000 "
            "S -7.00000000");
}

TEST(SessionTest, RedefinitionWithOtherInterface) {
  Session s = run("FUNCTION F(X)\nF = X\nEND\n\n"
                  "INTEGER FUNCTION F(X)\nF = X\nEND\n\n"      // not used yet
                  "FUNCTION F(X)\nF = X\nEND\n\n"
                  "PRINT *, F(1.0)\n\n"
                  "INTEGER FUNCTION F(X)\nF = X\nEND\n\n"
                  "SUBROUTINE S\nEND\nSUBROUTINE S\nEND\n\n"
                  "SUBROUTINE G\nENTRY F\nEND\n\n"
                  "PRINT *, F(2.0)\n");
  EXPECT_EQ(s.out, "1.00000000 2.00000000");
  EXPECT_EQ(s.err,
            "error: line 15: the definition of 'F' that earlier blocks use "
            "has another type, other ENTRYs or other alternate returns\n"
            "error: line 21: the block defines 'S' twice\n"
            "error: line 25: 'F' is defined in an earlier block, not as an "
            "ENTRY of 'G'\n");
}

// The GO TO tells only when it runs that it reaches a CALL.
TEST(SessionTest, RedefinitionReachedByAssignedGoTo) {
  EXPECT_EQ(output("SUBROUTINE S\nPRINT *, 'old'\nEND\n\n"
                   "ASSIGN 10 TO L\n10 CALL S\nN = N + 1\n\n"
                   "SUBROUTINE S\nPRINT *, 'new'\nEND\n\n"
                   "IF (N .LT. 2) GO TO L\n"),
            "old new");
}

TEST(SessionTest, RedefinitionWithAssignedFormat) {
  auto unit = [](const std::string& text) {
    return "SUBROUTINE S\nASSIGN 10 TO M\nWRITE (*, M) 1\n10 FORMAT (1X, '" +
           text + "', I2)\nEND\n\nCALL S\n\n";
  };
  EXPECT_EQ(output(unit("old") + unit("new")), "old 1 new 1");
}

// The result of a dummy function has room for that of any ENTRY, also of one
// that came after the call was compiled, and does not go over the argument.
TEST(SessionTest, LongerResultOfLaterEntry) {
  EXPECT_EQ(output("CHARACTER*7 D\nEXTERNAL D\n\n"
                   "CHARACTER*7 FUNCTION D(T)\nCHARACTER*(*) T\nD = T\n"
                   "END\n\n"
                   "SUBROUTINE Q(P)\nCHARACTER*(*) P\nCHARACTER B\nB = 'a'\n"
                   "PRINT *, P(B // 'bcdef')\nEND\n\n"
                   "CALL Q(D)\n\n"
                   "CHARACTER*7 FUNCTION D2(T)\nCHARACTER*(*) T\n"
                   "CHARACTER*200 E\nGO TO 10\nENTRY E(T)\n"
                   "10 E = REPEAT('E', 200)\nD2 = T\nEND\n\n"
                   "SUBROUTINE T\nCHARACTER*7 D2\nEXTERNAL D2\nCALL Q(D2)\n"
                   "END\n\nCALL T\n"),
            "abcdef abcdef");
}

// A PARAMETER without a valid value fails its block and stays undefined.
TEST(SessionTest, KindFoundInTheSession) {
  Session s = run("PARAMETER (K = INT(300, EXPONENT(1.0)))\n\n"
                  "PARAMETER (K = INT(3, TRANSFER(3, 1)))\n\n"
                  "PARAMETER (K = INT(5, EXPONENT(128.0)))\n\n"
                  "PRINT *, K, INT(300, EXPONENT(1.0))\n\n"
                  "PRINT *, K, INT(3000000000_8, TRANSFER(8, 1))\n");
  EXPECT_EQ(s.out, "5 3000000000");
  EXPECT_EQ(s.err,
            "error: line 1: constant expression exceeds the range of "
            "INTEGER*1\n"
            "error: line 3: invalid kind 3 for INTEGER in INT\n"
            "error: line 7: constant expression exceeds the range of "
            "INTEGER*1\n");
}

// A redefinition that does not compile fails the blocks that reach it only.
TEST(SessionTest, BrokenRedefinition) {
  Session s = run("SUBROUTINE S\nPRINT *, 'old'\nEND\n\nCALL S\n\n"
                  "SUBROUTINE S\nCALL T\nEND\n\nPRINT *, 1\n\nCALL S\n\n"
                  "SUBROUTINE T\nPRINT *, 't'\nEND\n\nCALL S\n");
  EXPECT_EQ(s.out, "old 1 t");
  EXPECT_EQ(s.err, std::string("error: line 8: the procedure 'T' ") +
                       UNDEFINED);
}

TEST(SessionTest, EntriesAndDummyProcedures) {
  EXPECT_EQ(output("INTRINSIC SIN\nEXTERNAL E\n\n"
                   "SUBROUTINE S(I)\nSAVE N\nN = N + I\nPRINT *, N\nRETURN\n"
                   "ENTRY E(X)\nPRINT *, X, N\nEND\n\n"
                   "SUBROUTINE CALLER(P, X)\nEXTERNAL P\nCALL P(X)\nEND\n\n"
                   "CALL S(3)\n\nCALL CALLER(E, 1.5)\n\nCALL E(2.5)\n"),
            "3 1.50000000 3 2.50000000 3");
}

// ------------------------------------------------------------------
// storage that grows
// ------------------------------------------------------------------

TEST(SessionTest, CommonGrows) {
  EXPECT_EQ(output("COMMON /B/ X, K(2)\nX = 1.5\nK(1) = 7\n\n"
                   "SUBROUTINE S(A, N)\nCOMMON /B/ X, K(2), Y(3000), C\n"
                   "REAL A(N)\nCHARACTER*3 C\n"
                   "Y(3000) = Y(3000) + X\nA(N) = A(N) + 1\n"
                   "PRINT *, X, K, Y(3000), '[', C, ']'\nC = 'abc'\nEND\n\n"
                   "I = 2\nPRINT *, X, K(I - 1)\n\nCALL S(X, 1)\n\n"
                   "FUNCTION T(Q)\nCOMMON /B/ X, K(2), Y(3000), C, Z(9000)\n"
                   "CHARACTER*3 C\nZ(9000) = Z(9000) + Q\n"
                   "T = Z(9000) + X\nPRINT *, C\nEND\n\n"
                   "R = T(1.0)\n\nCALL S(X, 1)\nQ = T(2.0)\n"
                   "PRINT *, R, Q, X\n"),
            "1.50000000 7 "
            "2.50000000 7 0 1.50000000 [ ] abc "
            "3.50000000 7 0 4.00000000 [abc] abc "
            "3.50000000 6.50000000 3.50000000");
}

TEST(SessionTest, EquivalenceWithCommonThatGrows) {
  EXPECT_EQ(output("COMMON /B/ A(2)\nEQUIVALENCE (A(2), X), (I, R)\n"
                   "X = 3.0\nR = 1.0\n\n"
                   "SUBROUTINE S\nCOMMON /B/ A(500)\nA(2) = A(2) + 1\n"
                   "A(500) = 1\nEND\n\n"
                   "CALL S\n\nPRINT *, X, A(2), I\nX = 9\nPRINT *, A\n"),
            "4.00000000 4.00000000 1065353216 0.00000000 9.00000000");
}

// Code from before a COMMON block moved finds all it names there: loops,
// texts, elements, arguments and arrays.
TEST(SessionTest, CompiledCodeFollowsCommon) {
  const std::string common = "CHARACTER*4 C\nDOUBLE PRECISION D\n"
                             "INTEGER*2 J\nCHARACTER*1 R\n";
  Session s = run(
      "COMMON /B/ I, J, X, D, C, A(3)\n" + common + "\n"
      "SUBROUTINE ADD(Y)\nY = Y + 0.5\nEND\n"
      "SUBROUTINE ADDALL(Y)\nDIMENSION Y(3)\nY(3) = Y(3) + 0.25\nEND\n"
      "SUBROUTINE TEXT(T)\nCHARACTER*(*) T\nT(3:3) = T(2:2)\nEND\n\n"
      "N = 0\n10 N = N + 1\nDO 20 I = 1, 3\n20 A(I) = A(I) + I\n"
      "DO 30 J = 1, 5, 2\n30 K = K + J\nDO 40 X = 1.0, 2.0\n"
      "40 K = K + X\nDO 50 D = 1D0, 3D0\n50 K = K + D\n"
      "C(2:2) = CHAR(96 + N)\nR = '7'\nREAD (R, '(A)') C(4:4)\n"
      "CALL ADD(X)\nCALL ADD(A(2))\nCALL ADDALL(A)\nCALL TEXT(C)\n\n"
      "SUBROUTINE SHOW\nCOMMON /B/ I, J, X, D, C, A(3), Z(50)\n" + common +
      "PRINT *, I, J, X, D, C, A\nEND\n\n"
      "CALL SHOW\n\nIF (N .LT. 3) GO TO 10\n\nCALL SHOW\nPRINT *, K\n");
  EXPECT_EQ(s.err, "");
  EXPECT_EQ(s.out,
            "4 7 3.50000000 4.0000000000000000 aa7 "
            "1.00000000 2.50000000 3.25000000 "
            // the way back runs the first CALL SHOW again
            "4 7 3.50000000 4.0000000000000000 bb7 "
            "2.00000000 5.00000000 6.50000000 "
            "4 7 3.50000000 4.0000000000000000 cc7 "
            "3.00000000 7.50000000 9.75000000 "
            "4 7 3.50000000 4.0000000000000000 cc7 "
            "3.00000000 7.50000000 9.75000000 54");
}

TEST(SessionTest, DiscardedDefinitionDoesNotGrowCommon) {
  Session s = run("COMMON /C/ I\nI = 1\n\n"
                  "BLOCK DATA\nCOMMON /C/ K(900)\nDATA K /900*8/\nEND\n\n"
                  "SUBROUTINE S\nCOMMON /C/ K(5)\nK(5) = 7\nPRINT *, K\n"
                  "END\n\nCALL S\n");
  EXPECT_EQ(s.out, "1 0 0 0 7");
  EXPECT_EQ(s.err, "error: line 6: DATA comes too late for the COMMON block "
                   "'/C/', which an earlier block uses\n");
}

// Tables that grow while arrays, refs and units exist.
TEST(SessionTest, ManyBlocks) {
  std::string input = "INTEGER S\nS = 0\n\nSUBROUTINE ADD(A, N, S)\n"
                      "INTEGER A(N), S\nDO 10 I = 1, N\n10 S = S + A(I)\n"
                      "END\n\n";
  int sum = 0;
  for (int i = 1; i <= 300; ++i) {
    std::string n = std::to_string(i);
    input += "SUBROUTINE U" + n + "(K)\nINTEGER W(3)\nSAVE W\n"
             "W(2) = W(2) + K\nCALL ADD(W, 3, K)\nEND\n\n"
             "V" + n + " = " + n + "\nK = V" + n + "\nCALL U" + n + "(K)\n"
             "S = S + K\n\n";
    sum += 2 * i;
  }
  input += "K = 5\nCALL U1(K)\nPRINT *, S, V1 + V300, K\n";
  EXPECT_EQ(output(input), std::to_string(sum) + " 301.000000 11");
}

TEST(SessionTest, InitialValuesOfCommon) {
  EXPECT_EQ(output("BLOCK DATA\nCOMMON /U/ K(3)\nDATA K /4, 5, 6/\nEND\n\n"
                   "I = 1\n\nSUBROUTINE S\nCOMMON /U/ K(3)\nPRINT *, K\n"
                   "K(2) = 9\nEND\n\nCALL S\n\n"
                   // the same values again are no change
                   "BLOCK DATA\nCOMMON /U/ K(3)\nDATA K /4, 5, 6/\nEND\n\n"
                   "CALL S\n"),
            "4 5 6 4 9 6");
}

// Also after the block got another place.
TEST(SessionTest, SameInitialValuesOfMovedCommon) {
  const std::string data =
      "BLOCK DATA\nCOMMON /B/ K(2)\nDATA K /4, 5/\nEND\n\n";
  EXPECT_EQ(output(data + "COMMON /B/ K(2)\nK(1) = 1\n\n"
                   "SUBROUTINE S\nCOMMON /B/ K(9)\nEND\n\n" + data +
                   "PRINT *, K\n"),
            "1 5");
}

// DATA is evaluated when its COMMON block gets its place, and not again for
// each later one: all together would be more than a program may have.
TEST(SessionTest, ManyCommonsAfterLargeData) {
  std::string input =
      "I = 1\n\nBLOCK DATA\nCOMMON /BIG/ A(1000000)\n"
      "DATA (A(I), I = 1, 1000000) /1000000*1.5/\nEND\n\n"
      "SUBROUTINE U\nCOMMON /BIG/ A(1000000)\nPRINT *, A(1000000)\nEND\n\n"
      "CALL U\n\n";
  for (int i = 1; i <= 110; ++i) {
    std::string n = std::to_string(i);
    input += "SUBROUTINE S" + n + "\nCOMMON /B" + n + "/ X\nX = X + 1\n"
             "END\n\nCALL S" + n + "\n\n";
  }
  EXPECT_EQ(output(input + "CALL U\n"), "1.50000000 1.50000000");
}

// One BLOCK DATA for blocks that are used one after the other, with lists
// that have values for two of them.
TEST(SessionTest, InitialValuesOfCommonsOneByOne) {
  EXPECT_EQ(output("BLOCK DATA\nCOMMON /A/ I(3) /B/ J(3) /C/ K(3)\n"
                   "DATA I(1) /1/\nDATA I(2), J(1) /2, 3/\n"
                   "DATA J(2), K(3) /4, 5/, K(1) /6/\nEND\n\n"
                   "L = 0\n\n"
                   "SUBROUTINE SA\nCOMMON /A/ I(3)\nPRINT *, I\nI(1) = 9\n"
                   "END\n"
                   "SUBROUTINE SB\nCOMMON /B/ I(3)\nPRINT *, I\nI(1) = 9\n"
                   "END\n"
                   "SUBROUTINE SC\nCOMMON /C/ I(3)\nPRINT *, I\nI(1) = 9\n"
                   "END\n\nCALL SA\n\nCALL SB\n\nCALL SC\n\n"
                   "CALL SA\nCALL SB\nCALL SC\n"),
            "1 2 0 3 4 0 6 0 5 9 2 0 9 4 0 9 0 5");
}

// The steps of a list count once, also when its COMMON blocks get their
// places one by one.
TEST(SessionTest, StepsOfDataCountOnce) {
  std::string input = "BLOCK DATA\n";
  std::string names;
  std::string calls;
  for (int i = 1; i <= 4; ++i) {
    std::string n = std::to_string(i);
    input += "COMMON /C" + n + "/ X" + n + "\n";
    names += ", X" + n;
    calls += "SUBROUTINE S" + n + "\nCOMMON /C" + n + "/ X\nPRINT *, X\n"
             "END\n\nCALL S" + n + "\n\n";
  }
  input += "DIMENSION R(1)\nCOMMON /R/ R\n"
           "DATA " + many_steps(120000) + names + " /4*1.5/\nEND\n\n";
  // the definition before or after the first use of one of them
  std::string first = "COMMON /C1/ X1\nI = 1\n\n";
  EXPECT_EQ(output("I = 1\n\n" + input + calls),
            "1.50000000 1.50000000 1.50000000 1.50000000");
  EXPECT_EQ(output(input + first + calls + "CALL S1\n"),
            "1.50000000 1.50000000 1.50000000 1.50000000 1.50000000");
}

// Nor does what a discarded block took of the limit stay: U is compiled, with
// its DATA, before V fails. Once it has stayed it counts.
TEST(SessionTest, StepsOfDiscardedDataDoNotCount) {
  Session s = run("DIMENSION Q(1)\nI = 1\n\n"
                  "SUBROUTINE U\nDIMENSION R(1)\nDATA " + many_steps(120000) +
                  ", Y /1.5/\nPRINT *, Y\nEND\n"
                  "SUBROUTINE V\nCALL NONE\nEND\n\n"
                  "CALL U\nCALL V\n\nCALL U\nCALL V\n\nCALL U\nCALL V\n\n"
                  "SUBROUTINE NONE\nEND\n\nCALL U\nCALL V\n\n"
                  "DATA " + many_steps(120000, "Q") + ", Z /1.5/\n");
  EXPECT_EQ(s.out, "1.50000000");
  std::vector<std::string> errors;
  std::istringstream lines(s.err);
  for (std::string line; std::getline(lines, line);)
    errors.push_back(line.substr(line.rfind(": ") + 2));
  const std::string missing = "the procedure 'NONE' is not defined yet";
  EXPECT_EQ(errors, (std::vector<std::string>{
                        missing, missing, missing,
                        "the implied DOs in DATA take more than 200000000 "
                        "steps"}));
}

// DATA for COMMON blocks that have their values is not evaluated again: it
// takes as long to use the blocks one by one as at once.
TEST(SessionTest, DataOfUsedCommonsTakesNoTime) {
  constexpr int COMMONS = 20;
  std::string data = "BLOCK DATA\nCOMMON /R/ R(1)\n";
  std::string units;
  std::string calls[2];
  for (int i = 1; i <= COMMONS; ++i) {
    std::string n = std::to_string(i);
    data += "COMMON /C" + n + "/ X" + n + "\n"
            "DATA ((R(I), I = 1, 0), J = 1, 200000), X" + n + " /1.5/\n";
    units += "SUBROUTINE S" + n + "\nCOMMON /C" + n + "/ X\nX = X + 1\nEND\n";
    calls[0] += "CALL S" + n + "\n";
    calls[1] += "CALL S" + n + "\n\n";
  }
  std::clock_t times[2];
  for (int i = 0; i < 2; ++i) {
    std::clock_t start = std::clock();
    EXPECT_EQ(output("I = 1\n\n" + data + "END\n\n" + units + "\n" +
                     calls[i]), "");
    times[i] = std::clock() - start;
  }
  EXPECT_LT(times[1], 3 * times[0]);
}

// A block that the compiler rejects takes what is known of its array bounds
// with it.
TEST(SessionTest, BoundsOfDiscardedBlocksAreForgotten) {
  std::string text = "DIMENSION X(SIZEOF(Y))\n\n";
  std::string errors;
  std::string printed;
  for (int k = 2; k <= 20; ++k) {
    std::string n = std::to_string(k);
    text += "DIMENSION A(1+" + n + "), B(SIZE(A)), Y(2), C(SIZE(X))\n"
            "CALL NONE\n\n"
            "DIMENSION D" + n + "(2+" + n + "), E" + n + "(SIZE(D" + n +
            "))\nDATA E" + n + "(" + std::to_string(k + 2) + ") /1.0/\n\n";
    errors += "error: line " + std::to_string(6 * k - 8) +
              ": the procedure 'NONE' " + UNDEFINED;
    printed += " " + std::to_string(k + 2);
  }
  text += "PRINT *, SIZE(X)\n";
  for (int k = 2; k <= 20; ++k)
    text += "PRINT *, SIZE(E" + std::to_string(k) + ")\n";
  Session s = run(text);
  EXPECT_EQ(s.err, errors);
  EXPECT_EQ(s.out, "4" + printed);
}

// A substring gives a COMMON element that is CHARACTER blanks around it, but
// not again when it has another value.
TEST(SessionTest, SameInitialValueOfPartOfText) {
  const std::string data = "BLOCK DATA\nCOMMON /C/ E(2)\nCHARACTER*4 E\n"
                           "DATA E(1)(1:1) /'A'/\nEND\n\n";
  EXPECT_EQ(output(data + "COMMON /C/ E(2)\nCHARACTER*4 E\nPRINT *, E\n"
                   "E(1) = 'wxyz'\n\n" + data +
                   "SUBROUTINE S\nCOMMON /C/ E(2), F(3)\nCHARACTER*4 E, F\n"
                   "PRINT *, E, F, '|'\nEND\n\nCALL S\n"),
            "A wxyz |");
}

TEST(SessionTest, LateData) {
  Session s = run("COMMON /C/ I\nI = 1\n\nDATA I /3/\n\n"
                  "BLOCK DATA\nCOMMON /C/ I\nDATA I /3/\nEND\n\n"
                  "DATA K /3/\n\nPRINT *, K, I\n\nDATA K /4/\n\n"
                  "PRINT *, K, I\n");
  EXPECT_EQ(s.out, "3 1 3 1");
  EXPECT_EQ(s.err,
            "error: line 4: DATA comes too late for 'I', which has a value "
            "since an earlier block\n"
            "error: line 8: DATA comes too late for the COMMON block '/C/', "
            "which an earlier block uses\n"
            "error: line 15: DATA comes too late for 'K', which has a value "
            "since an earlier block\n");
}

// Before the first executable statement all DATA counts, and conflicts are
// found in the block that makes them.
TEST(SessionTest, DataBeforeTheFirstStatement) {
  Session s = run("COMMON /C/ I, J\nDATA I /3/\n\n"
                  "BLOCK DATA\nCOMMON /C/ I, J\nDATA I, J /4, 5/\nEND\n\n"
                  "INTEGER A(2)\nEQUIVALENCE (A(1), K)\nDATA K /1/\n\n"
                  "DATA A /2, 2/\n\nDATA A(2) /8/\n\nPRINT *, I, J, A\n");
  EXPECT_EQ(s.out, "3 0 1 8");
  EXPECT_EQ(s.err,
            "error: line 6: the COMMON block '/C/' has other initial values "
            "at line 2\n"
            "error: line 11: DATA gives 'A' and 'K', which share storage, "
            "different values\n");
}

// ------------------------------------------------------------------
// errors
// ------------------------------------------------------------------

// A session with blocks that do not compile has the same code and storage as
// one without them.
TEST(SessionTest, DiscardedBlocksLeaveNothing) {
  const std::vector<std::string> good = {
    "COMMON /C/ P(3)\nF(X) = X + 1\nDATA P /1, 2, 3/\n\n",
    "ASSIGN 10 TO L\n10 I = I + 1\nPRINT *, I, P\n\n",
    "SUBROUTINE S(A)\nCOMMON /D/ Z\nDATA Z /4.0/\nPRINT *, A, SIN(A)\nEND\n\n",
    "IF (I .LT. 3) GO TO L\n\n",
    "CALL S(F(1.0))\nPRINT *, 'text'\n\n",
    "20 FORMAT (1X, F4.1)\nASSIGN 20 TO M\nWRITE (*, M) P(1)\n\n",
    "DO 30 I = 1, 2\nDO 30 J = 1, 2\nIF (I .EQ. J) GO TO 30\n30 K = K + 1\n",
  };
  const std::string bad =
      "77 Q1 = F(2.5)\nDATA Q2 /9.0/\nASSIGN 77 TO L1\nASSIGN 78 TO L2\n"
      "IF (Q1 .GT. 9.0) GO TO L1\nWRITE (*, L2) Q1\n78 FORMAT (F7.3)\n"
      "DO 79 I1 = 1, 3\nDO 79 I2 = 1, 3\nIF (I2 .EQ. 2) GO TO 79\n"
      "79 Q3 = Q3 + MOD(I1, 2)\nCALL S(TAN(Q1))\nCALL NONE('other')\n\n"
      "SUBROUTINE BAD\nCOMMON /C/ P(900)\nDATA P /900*8.0/\nEND\n"
      "SUBROUTINE BAD\nEND\n\n";
  Config config;
  config.debug_bytecode = true;
  std::string plain;
  std::string mixed;
  for (const std::string& block : good) {
    plain += block;
    // the same number of lines, so that those of the listings are equal
    plain += std::string(static_cast<std::size_t>(
        std::count(bad.begin(), bad.end(), '\n')), '\n');
    mixed += block;
    if (block == good.back()) mixed += "\n";
    mixed += bad;
  }
  Session expected = run(plain, config);
  Session s = run(mixed, config);
  EXPECT_EQ(expected.err, "");
  EXPECT_NE(s.err, "");
  EXPECT_EQ(s.out, expected.out);
}

TEST(SessionTest, ErrorWithinCalls) {
  Session s = run("SUBROUTINE A(N)\nCALL B(N)\nEND\n"
                  "SUBROUTINE B(N)\nCHARACTER*(N) T\nT = 'x'\n"
                  "PRINT *, T, 6 / (N - 1)\nEND\n\n"
                  "K = 1\n\nK = 5\nCALL A(1)\nK = 6\n\n"
                  "PRINT *, K\nCALL A(3)\n");
  EXPECT_EQ(s.out, "5 x 3");
  EXPECT_EQ(s.err, "runtime error: line 7: integer division by zero (in 'B', "
                   "called at line 2 of 'A', called at line 13)\n");
}

// The declarations of a block that failed stay.
TEST(SessionTest, RunTimeErrorKeepsDeclarations) {
  Session s = run("INTEGER X(3)\nX(1) = 4\nI = 4\nX(I) = 1\n\n"
                  "PRINT *, X\n");
  EXPECT_EQ(s.out, "4 0 0");
  EXPECT_EQ(s.err, "runtime error: line 4: subscript 4 of dimension 1 of the "
                   "array 'X' is outside its bounds 1:3\n");
}

TEST(SessionTest, ErrorWithinIo) {
  interp_test::TempDirectory directory;
  Session s = run("DIMENSION Q(3)\nOPEN (11, FILE='f')\n"
                  "OPEN (12, FILE='u', FORM='UNFORMATTED')\nI = 0\n"
                  "WRITE (11, '(2I4)') 1, 2\nWRITE (12) 1.5, 2.5\n\n"
                  "WRITE (11, '(2I4)') 3, 1 / I\n\n"
                  "WRITE (12) 3.5, 1 / I\n\n"
                  "PRINT *, 'lost', 1 / I\n\n"
                  "WRITE (11, '(2I4)') 5, 6\nWRITE (12) 7.5\nREWIND 11\n"
                  "REWIND 12\n\n"
                  "READ (11, *) J, Q(9)\n\nREAD (12) X, Q(9 + I)\n\n"
                  "READ (11, *) J, K\nREAD (12) X\nPRINT *, J, K, X\n");
  EXPECT_EQ(s.out, "5 6 7.50000000");
  EXPECT_EQ(s.err, "runtime error: line 8: integer division by zero\n"
                   "runtime error: line 10: integer division by zero\n"
                   "runtime error: line 12: integer division by zero\n"
                   "runtime error: line 19: subscript 9 of dimension 1 of "
                   "the array 'Q' is outside its bounds 1:3\n"
                   "runtime error: line 21: subscript 9 of dimension 1 of "
                   "the array 'Q' is outside its bounds 1:3\n");
}

// The specifiers of a statement that failed are not those of the next one.
TEST(SessionTest, ErrorWithinSpecifiers) {
  interp_test::TempDirectory directory;
  Session s = run("DIMENSION K(3)\nI = 0\n"
                  "OPEN (12, FILE='d', ACCESS='DIRECT', RECL=8)\n\n"
                  "WRITE (12, REC=1, IOSTAT=K(1 / I)) 7\n\n"
                  "PRINT *, 'a'\n\n"
                  "OPEN (13, FILE='f', RECL=1 / I)\n\n"
                  "OPEN (14, STATUS='SCRATCH')\nPRINT *, 'b'\n");
  EXPECT_EQ(s.out, "a b");
  EXPECT_EQ(s.err, "runtime error: line 5: integer division by zero\n"
                   "runtime error: line 9: integer division by zero\n");
}

// One that fails when it has some of its specifiers does not leave them to
// the next statement.
TEST(SessionTest, IostatWithoutStorage) {
  struct Case {
    const char* statement;
    const char* next;
    const char* out;
  };
  const Case cases[] = {
    {"WRITE (11, '(1X,''stale'',I9)', IOSTAT=K) 5", "PRINT *, 7", "7"},
    {"WRITE (11, IOSTAT=K) 5", "PRINT *, 'text'", "text"},
    {"READ (11, REC=3, IOSTAT=K) I", "PRINT *, 'text'", "text"},
    {"INQUIRE (UNIT=17, IOSTAT=K, OPENED=L)", "PRINT *, 'text'", "text"},
    {"INQUIRE (FILE='stale', IOSTAT=K, OPENED=L)",
     "OPEN (18, STATUS='SCRATCH')\nPRINT *, 'ok'", "ok"},
    {"OPEN (18, FILE='stale', STATUS='NEW', FORM='UNFORMATTED', IOSTAT=K)",
     "OPEN (19)\nWRITE (19, *) 'x'\nPRINT *, 'ok'", "ok"},
  };
  for (const Case& c : cases) {
    SCOPED_TRACE(c.statement);
    interp_test::TempDirectory directory;
    Session s = run("SUBROUTINE T(K)\nINTEGER*8 K\nLOGICAL L\n" +
                    std::string(c.statement) + "\nEND\n\nI = 0\n"
                    "CALL T(I)\n\n" + c.next + "\n");
    EXPECT_EQ(s.out, c.out);
    EXPECT_EQ(s.err, "runtime error: line 4: the variable of IOSTAT= has no "
                     "storage (in 'T', called at line 8)\n");
    EXPECT_FALSE(std::filesystem::exists("fort.17"));
    EXPECT_FALSE(std::filesystem::exists("stale"));
  }
}

// What the compiler computes is not in the note of STOP, what earlier blocks
// did is.
TEST(SessionTest, FloatingPointExceptions) {
  Session s = run("I = 1\n\nD = EXP(-90.0)\nY = SQRT(2.0) * 1D-300\n\n"
                  "STOP\n");
  EXPECT_EQ(s.err, "");
  s = run("X = 1.0 / Y\n\nD = EXP(-90.0)\n\nSTOP\n");
  EXPECT_EQ(s.err, "Note: The following floating-point exceptions are "
                   "signalling: IEEE_DIVIDE_BY_ZERO\n");
}

// ------------------------------------------------------------------
// the end, and input
// ------------------------------------------------------------------

TEST(SessionTest, StopEndsTheSession) {
  Session s = run("OPEN (11, STATUS='SCRATCH')\nX = 1.0 / Y\n\nSTOP 300\n\n"
                  "PRINT *, 1\n");
  EXPECT_EQ(s.out, "");
  EXPECT_EQ(s.err, "Note: The following floating-point exceptions are "
                   "signalling: IEEE_DIVIDE_BY_ZERO\nSTOP 300\n");
  EXPECT_EQ(s.status, 300 & 0xFF);
  s = run("SUBROUTINE S\nSTOP 'bye'\nEND\n\nCALL S\n\nPRINT *, 1\n");
  EXPECT_EQ(s.err, "STOP bye\n");
  EXPECT_EQ(s.status, 0);
  EXPECT_EQ(run("CALL EXIT(4)\n\nSTOP 5\n").status, 4);
  EXPECT_EQ(run("PRINT *, 1\nRETURN\n\nPRINT *, 2\n").out, "1");
}

TEST(SessionTest, EndOfInputClosesUnits) {
  interp_test::TempDirectory directory;
  EXPECT_EQ(output("OPEN (11, FILE='f')\nWRITE (11, *) 42\n"), "");
  EXPECT_EQ(output("OPEN (11, FILE='f')\nREAD (11, *) I\nPRINT *, I\n"), "42");
}

TEST(SessionTest, ReadTakesTheLinesAfterTheBlock) {
  Session s = run("READ *, I, J\n\n1\n2 rest\nPRINT *, I + J\n\n"
                  "READ (5, '(I2)') I\nREAD (5, 10) J\n10 FORMAT (I1, $)\n\n"
                  "1234\n56\nPRINT *, I, J\n\n"
                  "PAUSE\nPRINT *, 'on'\n\ngo\n"
                  "READ (5, *, END=20) K\n20 PRINT *, 'end'\n");
  EXPECT_EQ(s.out, "3 12 5 on end");
  EXPECT_NE(s.err.find("RESUMED\n"), std::string::npos) << s.err;
}

TEST(SessionTest, LinesOfErrorsCountInputOfReads) {
  Session s = run("READ *, I\n\n0\n\nJ = 1 / I\n\nREAD *, I\n\nx y\n\n"
                  "J = = 1\n");
  EXPECT_EQ(s.err, "runtime error: line 5: integer division by zero\n"
                   "runtime error: line 7: 'x' is not an integer\n"
                   "error: line 11: unexpected '='\n");
}

// The lines before the present one may be statements: there is no way back.
TEST(SessionTest, StandardInputHasNoPositions) {
  // a session that starts again ends there
  Session s = run("N = N + 1\nIF (N .GT. 1) STOP 1\nREAD *, I\n\n7\n\n"
                  "REWIND 5\n\nBACKSPACE 5\n\nPRINT *, I\n");
  EXPECT_EQ(s.out, "7");
  EXPECT_EQ(s.err,
            "runtime error: line 7: cannot rewind the unit: Illegal seek\n"
            "runtime error: line 9: cannot backspace the unit: Illegal seek\n");
}

TEST(SessionTest, PromptFollowsOutput) {
  std::istringstream in("WRITE (*, '(1X, A, $)') 'n?'\n\nPRINT *, 1\n");
  std::ostringstream out;
  std::ostringstream err;
  run_repl(in, out, err, Config{});
  // a prompt before every line, and one before the end of input
  EXPECT_EQ(out.str(), "             n?                       1\n");
}

// ------------------------------------------------------------------
// the state of intrinsics (ADR-058)
// ------------------------------------------------------------------

// The block after the one with the FGET is what it has left of the input.
TEST(SessionTest, FgetTakesLinesOfTheSession) {
  EXPECT_EQ(output("CHARACTER*1 C\nCALL FGET(C)\nPRINT *, C\n\nxyz\n"
                   "PRINT *, 5\n\n"
                   "CALL FSEEK(5, 0, 0, I)\nPRINT *, I, FTELL(5)\n\n"
                   "PRINT *, 6\n"),
            "x 5 -1 -1 6");
}

TEST(SessionTest, StateOfIntrinsicsStays) {
  std::string seed = "CALL RANDOM_SEED(PUT=K)\nCALL RANDOM_NUMBER(X)\n\n";
  std::string numbers = "REAL X, Y(2)\nINTEGER K(8)\nDATA K /8*5/\n\n";
  Session s = run(numbers + seed + "CALL RANDOM_NUMBER(Y(1))\n\n" +
                  // an error takes nothing back
                  "OPEN (9, FILE='no such file', STATUS='OLD')\n\n" +
                  "PRINT *, IERRNO() .NE. 0\n\n" +
                  "CALL RANDOM_NUMBER(Y(2))\n\n" + seed +
                  "CALL RANDOM_NUMBER(X)\nPRINT *, X .EQ. Y(1)\n"
                  "CALL RANDOM_NUMBER(X)\nPRINT *, X .EQ. Y(2)\n");
  EXPECT_EQ(s.out, "T T T");
  EXPECT_NE(s.err.find("no such file"), std::string::npos) << s.err;
}

// Array expressions, with COMMON that grows between them, and an error in the
// middle of an assignment: what it had stored stays, as after an error in a
// DO loop, and the temporary values are gone.
TEST(SessionTest, ArrayExpressions) {
  Session s = run("INTEGER K(3), M(3)\nCOMMON /C/ L(2)\nK = 4\n\n"
                  "M = K + 1\nL = 7\nPRINT *, M, SUM(M*K), L*2\n\n"
                  "K(2) = 0\nM = 8/K\n\n"
                  "PRINT *, M, K + M\n\n"
                  "M = K + N(1)\n\n"
                  "K = MAXLOC(K)\n\n"
                  "SUBROUTINE S(A, N)\nINTEGER A(N), B(N+1)\n"
                  "COMMON /C/ I(5)\nDATA B /3*2/\nEND\n\n"
                  "SUBROUTINE T(A, N)\nINTEGER A(N)\nCOMMON /C/ I(5)\n"
                  "I = I(1) + 1\nA = A + SUM(I)\nEND\n\n"
                  "CALL T(M, 3)\nPRINT *, M, L, MAXLOC(M*2, 1)\n\n"
                  "K = M\nPRINT *, COUNT(K .EQ. M), K - M\n");
  EXPECT_EQ(s.out, "5 5 5 60 14 14 2 5 5 6 5 9 42 45 45 8 8 2 3 0 0 0");
  EXPECT_NE(s.err.find("integer division by zero"), std::string::npos)
      << s.err;
  EXPECT_NE(s.err.find("the value of MAXLOC differ"), std::string::npos)
      << s.err;
}

// The values of functions are arrays of one block only.
TEST(SessionTest, ArrayFunctions) {
  Session s = run("INTEGER M(2,2), N(2,2), I(2)\nM = 1\nM(1,2) = 3\n\n"
                  "N = MATMUL(TRANSPOSE(M), M)\nPRINT *, N\n\n"
                  "I = SUM(N, 3)\n\n"
                  "K = 5\nI = SUM(N, K)\n\n"
                  "I = MAXLOC(N) + SPREAD(K, 1, 2)\nPRINT *, I, SHAPE(N)\n\n"
                  "SUBROUTINE T(A, N)\nINTEGER A(N, N)\n"
                  "A = CSHIFT(A, SUM(A, 1), N)\nEND\n\n"
                  "CALL T(M, 2)\nPRINT *, M\n\n"
                  "M = RESHAPE(I, SHAPE(M), PAD=I)\nPRINT *, M\n");
  EXPECT_EQ(s.out, "2 4 4 10 7 7 2 2 1 1 3 1 7 7 7 7");
  EXPECT_NE(s.err.find("the array argument of SUM has no dimension 3"),
            std::string::npos) << s.err;
  EXPECT_NE(s.err.find("the array argument of SUM has no dimension 5"),
            std::string::npos) << s.err;
}

// A block that fails while it is compiled leaves neither an open loop nor the
// hidden cells of its loops: what the next block declares may be there.
TEST(SessionTest, ArrayExpressionsAfterErrors) {
  Session s = run("INTEGER K(3), M(3)\nK = 4\n\n"
                  "PRINT *, REAL(K, 16) + 1\n\n"
                  "I = K\n\n"
                  "M = K + 1\nGOTO 77\n\n"
                  "I1 = 1\nI2 = 2\nI3 = 3\nI4 = 4\nI5 = 5\nI6 = 6\n"
                  "I7 = 7\nI8 = 8\nI9 = 9\nM = K + I9\n"
                  "PRINT *, M, I1, I2, I3, I4, I5, I6, I7, I8, I9\n");
  EXPECT_EQ(s.out, "13 13 13 1 2 3 4 5 6 7 8 9");
  EXPECT_NE(s.err.find("the type REAL*16 is not supported yet"),
            std::string::npos) << s.err;
  EXPECT_NE(s.err.find("the array 'K' without subscripts where a scalar is "
                       "needed"), std::string::npos) << s.err;
  EXPECT_NE(s.err.find("77"), std::string::npos) << s.err;
}

TEST(SessionTest, ArgumentsAndCommands) {
  EXPECT_EQ(output("CHARACTER*12 C\nCALL GETARG(0, C)\n"
                   "PRINT *, C, IARGC()\n\n"
                   "I = SIGNAL(30, 1)\nCALL SYSTEM('exit 2', J)\n\n"
                   "PRINT *, I, J, SIGNAL(30, 0)\n"),
            "f77interpret 0 0 512 1");
}

// Constants of arrays that an earlier block has declared, and errors in them.
TEST(SessionTest, ConstantsOfArrays) {
  EXPECT_EQ(output("INTEGER A(3, 4)\n\n"
                   "PARAMETER (N = SUM(SHAPE(A)))\n\n"
                   "INTEGER B(SIZE(TRANSPOSE(A), 1), N)\n\n"
                   "PRINT *, N, SHAPE(B)\n"),
            "7 4 7");
  Session s = run("INTEGER A(3, 4)\n\nPARAMETER (N = SUM(A))\n\n"
                  "PARAMETER (N = SUM(SHAPE(A)))\n\nPRINT *, N\n");
  EXPECT_EQ(s.out, "7");
  EXPECT_NE(s.err.find("is not a constant"), std::string::npos) << s.err;
}

// What such a constant raises while it is computed is not the program's.
TEST(SessionTest, ExceptionsOfConstants) {
  const std::string data =
      "DATA V(COUNT(SHAPE(A)*1E30*1E30 .GT. 1.0)) /5/\n";
  Session s = run("INTEGER A(3, 4), V(3)\n\nX = 1\n\n" + data +
                  "PRINT *, V(2)\n\nSTOP\n");
  EXPECT_EQ(s.out, "5");
  EXPECT_EQ(s.err, "");
  // but the program's own are still there after one
  s = run("INTEGER A(3, 4), V(3)\n\nX = 1E30\nX = X*X\n\n" + data +
          "\nSTOP\n");
  EXPECT_EQ(s.err, "Note: The following floating-point exceptions are "
                   "signalling: IEEE_OVERFLOW_FLAG\n");
}

// Blocks and units compiled after the first procedure as a handler look for
// signals; what was compiled before does not, and a signal that comes there
// waits (ADR-062).
TEST(SessionTest, HandlersOfSignals) {
  const std::string units =
      "SUBROUTINE H(N)\nCOMMON K\nK = K + N\nEND\n\n"
      "SUBROUTINE OLD\nCOMMON K\nINTEGER GETPID\n"
      "CALL KILL(GETPID(), 30)\nPRINT *, 'OLD', K\nEND\n\n"
      "SUBROUTINE NEW\nCOMMON K\nINTEGER GETPID\n"
      "CALL KILL(GETPID(), 30)\nPRINT *, 'NEW', K\nEND\n\n"
      "COMMON K\nEXTERNAL H\nINTEGER GETPID\nCALL SIGNAL(30, 1)\n\n"
      "CALL OLD\n\nCALL SIGNAL(30, H)\n\n";
  EXPECT_EQ(output(units +
                   "CALL OLD\n\nPRINT *, K\n\nCALL NEW\n\n"
                   "CALL KILL(GETPID(), 30)\n\nPRINT *, K\n\n"
                   "CALL SIGNAL(30, 1)\nCALL KILL(GETPID(), 30)\n"
                   "PRINT *, K\n"),
            "OLD 0 OLD 0 30 NEW 60 90 90");
  // a block that fails after its handler was set, and STOP in one
  Session s = run(units + "CALL KILL(GETPID(), 30)\nI = 0\nI = 1/I\n\n"
                  "PRINT *, K\n\nSUBROUTINE H(N)\nSTOP 6\nEND\n\n"
                  "CALL KILL(GETPID(), 30)\n\nPRINT *, 'NO'\n");
  EXPECT_EQ(s.out, "OLD 0 30");
  EXPECT_EQ(s.status, 6);
}

// A handler of SIGINT cannot keep Ctrl-C from ending a session whose loop has
// no polls: the second one does.
TEST(SessionTest, InterruptOfALoopWithoutPolls) {
  const std::string text =
      "SUBROUTINE H\nPRINT *, 'H'\nEND\n\n"
      "SUBROUTINE S(N)\nINTEGER GETPID\nDO 10 I = 1, N\n"
      "10 CALL KILL(GETPID(), 2)\nEND\n\n"
      "EXTERNAL H\nCALL S(0)\n\nCALL SIGNAL(2, H)\n\n";
  EXPECT_EQ(output(text + "CALL S(1)\n\nPRINT *, 1\n"), "H 1");
  EXPECT_EXIT(output(text + "CALL S(2)\n"), testing::KilledBySignal(SIGINT),
              "");
}

// Array constructors in blocks, after ones that failed in the parser, in the
// compiler and when they ran, and in units when storage moves.
TEST(SessionTest, ArrayConstructors) {
  EXPECT_EQ(output("INTEGER K(3)\nK = [(I*I, I=1,3)]\n\nPRINT *, K, I\n\n"
                   "DO 10 J = 1, 2\n"
                   "10 PRINT *, (/ [(I, I=1,J)], 9 /)\n\n"
                   "SUBROUTINE S(N)\nCOMMON /C/ L(2)\n"
                   "L = [N,N]\nPRINT *, [((I*J, I=1,J), J=1,N), L]\n"
                   "END\n\nCALL S(2)\n\n"
                   "SUBROUTINE T\nCOMMON /C/ L(3000)\n"
                   "L = [(I, I=1,3000)]\nEND\n\nCALL T\nCALL S(2)\n\n"
                   "PRINT *, [CHARACTER(2) :: 'a', 'bcd']\n"),
            "1 4 9 0 1 9 1 2 9 1 2 4 2 2 1 2 4 2 2 a bc");
  Session s = run("PRINT *, [1,\n\nPRINT *, [(I, I=1,2),2.5]\n\n"
                  "I = 5\n\nPRINT *, [(7/(I-2), I=1,3)]\n\n"
                  "PRINT *, I, [(I, I=I,I+1)], (/8/)\n");
  EXPECT_EQ(s.out, "5 5 6 8");
  EXPECT_NE(s.err.find("line 1: "), std::string::npos) << s.err;
  EXPECT_NE(s.err.find("line 3: an item of type REAL"), std::string::npos)
      << s.err;
  EXPECT_NE(s.err.find("line 7: integer division by zero"), std::string::npos)
      << s.err;
}

// ------------------------------------------------------------------
// options
// ------------------------------------------------------------------

TEST(SessionTest, DebugBytecodeDoesNotRun) {
  Config config;
  config.debug_bytecode = true;
  Session s = run("INTEGER I\n\nI = 3\n\nPRINT *, I\nSTOP 4\n", config);
  EXPECT_EQ(s.err, "");
  EXPECT_EQ(s.status, 0);
  EXPECT_EQ(s.out,
            "storage 4 bytes, stack 1 slots 0 I (4 bytes) "
            "000000 3 CONST_I 3 000002 | STORE_4 0 ; I 000004 | JUMP -> 6 "
            "000006 | SUSPEND "
            "storage 4 bytes, stack 1 slots 000007 5 OUT_BEGIN 0 "
            "000009 | LOAD_I4 0 ; I 000011 | OUT_I 4 000013 | OUT_END "
            "000014 6 CONST_I 4 000016 | STOP_I 000017 | JUMP -> 19 "
            "000019 | SUSPEND");
}

TEST(SessionTest, DebugTraceRuns) {
  Config config;
  config.debug_trace = true;
  Session s = run("I = 3\n\nPRINT *, I\n", config);
  EXPECT_EQ(s.out, "3");
  EXPECT_NE(s.err.find("STORE_4"), std::string::npos) << s.err;
}

TEST(SessionTest, DebugTokenizerDoesNotRun) {
  Config config;
  config.debug_tokenizer = true;
  EXPECT_EQ(run("STOP 3\n", config).status, 0);
}

} // namespace f77i
