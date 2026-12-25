#include <initializer_list>
#include <string>

#include <gtest/gtest.h>

#include <interp_fixture.h>
#include <temp_directory.h>

// Formatted READ (ADR-052), beside the programs read_fields, read_records
// and internal_reads. Expected values are those of gfortran -std=legacy
// (GCC 16) unless a test says otherwise.

namespace f77i {

using interp_test::Result;
using interp_test::run;


namespace {

struct ReadFormat : interp_test::FileTest {};

} // namespace

TEST_F(ReadFormat, CommaEndsTheFieldOfANumber) {
  Result r = run({"CHARACTER*3 C", "LOGICAL L", "OPEN (10, FILE='a')",
                  "WRITE (10, '(A)') '1,2.5,T,abc', '1,234'", "REWIND 10",
                  "READ (10, '(I5, F5.0, L5, A3)') I, X, L, C",
                  "READ (10, '(I1, I3)') J, K",
                  "PRINT '(I2, F4.1, L2, 1X, A, 2I3)', I, X, L, C, J, K",
                  "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " 1 2.5 T abc  1  0\n");
}

// BLANK= holds until a BN or BZ, which end with the statement
TEST_F(ReadFormat, BlanksAndZeros) {
  Result r = run({"OPEN (10, STATUS='SCRATCH', BLANK='ZERO')",
                  "WRITE (10, '(A)') '1 2 ', '1 2 ', '1 2'", "REWIND 10",
                  "READ (10, '(BN, I4)') I", "READ (10, '(I4)') J",
                  "READ (10, '(I4)') K", "PRINT *, I, J, K", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          12        1020        1020\n");
}

// A NUL ends digits, but not the field of a REAL or LOGICAL value.
TEST_F(ReadFormat, NulCharacters) {
  Result r = run({"LOGICAL L", "CHARACTER*4 C", "C = '1' // CHAR(0) // 'x'",
                  "READ (C, '(I4)') I", "READ (C, '(Z4)') J",
                  "C = '-' // CHAR(0) // '3'", "READ (C, '(I4)') K",
                  "PRINT *, I, J, K", "C = '1 ' // CHAR(0) // '3'",
                  "READ (C, '(BZ, I4)') I", "READ (C, '(F4.0)', IOSTAT=J) X",
                  "READ (C, '(1X, L3)', IOSTAT=K) L", "PRINT *, I, J, K",
                  "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           1           1           0\n"
                   "          10        5010        5010\n");
}

// The blanks at the end of a variable are cut off, so nothing follows the
// sign, unless the format has a slash or BZ; those of an array stay.
TEST_F(ReadFormat, SignBeforeTheLastBlanks) {
  Result r = run({"CHARACTER*8 C, A(1)", "CHARACTER*9 F(5)",
                  "DATA A(1) /'-'/", "DATA F(1), F(2) /'(I3)', '(I3,1X)'/",
                  "DATA F(3), F(4) /'(I3,/)', '(I3,BZ)'/",
                  "DATA F(5) /'(I3,BN)'/", "C = '-'", "DO 10 J = 1, 5",
                  "READ (C, F(J), IOSTAT=K) I", "   10 PRINT *, K",
                  "READ (A, '(I3)', IOSTAT=K) I", "PRINT *, K",
                  "READ (A(1), '(I3)', IOSTAT=K) I", "PRINT *, K",
                  "C = '-   5'", "READ (C, '(I3)', IOSTAT=K) I", "PRINT *, K",
                  "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "        5010\n        5010\n           0\n"
                   "           0\n        5010\n           0\n"
                   "        5010\n           0\n");
}

// TL counts from where the field before it ends, also after the last
// character that is no blank or the end of the variable. gfortran counts
// from that character: 'KEY', 'XX 12' and '12'.
TEST_F(ReadFormat, LeftFromTheLastBlanks) {
  Result r = run({"CHARACTER*8 C, A, B", "C = 'KEY'",
                  "READ (C, '(A8, TL4, A4)') A, B", "PRINT *, A, '[', B",
                  "C = 'KEYXX 12'", "READ (C, '(5X, A5, TL5, A5)') A, B",
                  "PRINT *, A, '[', B", "READ (C, '(5X, A5, TL5, I3)') A, I",
                  "PRINT *, A, I", "C = '12'",
                  "READ (C, '(I4, TL2, A2)') I, B", "PRINT *, I, '[', B",
                  "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " KEY     [        \n  12     [ 12     \n"
                   "  12               12\n          12 [        \n");
}

TEST_F(ReadFormat, ShortRecordsAreBlank) {
  Result r = run({"CHARACTER*4 C, D", "I = 5", "X = 5", "C = 'zzzz'",
                  "D = 'zzzz'", "OPEN (10, FILE='a')",
                  "WRITE (10, '(A)') 'ab', ' '", "REWIND 10",
                  "READ (10, '(A4, I3, F4.1, A)') C, I, X, D",
                  "PRINT *, C, I, X, D, '|'", "READ (10, '(10X, I3)') J",
                  "PRINT *, J", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " ab             0   0.00000000         |\n           0\n");
}

// A wrong value ends the record; a wrong descriptor leaves it open.
TEST_F(ReadFormat, ErrorLeavesTheItemAndTheRest) {
  Result r = run({"OPEN (10, FILE='a')",
                  "WRITE (10, '(A)') '  1  x  3', '  4  5'", "REWIND 10",
                  "I = -1", "J = -1", "K = -1",
                  "READ (10, '(3I3)', IOSTAT=L) I, J, K", "PRINT *, I, J, K, L",
                  "READ (10, '(I3, F3.0)', IOSTAT=L) I, J", "PRINT *, I, J, L",
                  "READ (10, '(I3)') J", "READ (10, '(I3)', IOSTAT=L) K",
                  "PRINT *, J, K, L", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "           1          -1          -1        5010\n"
            "           4          -1        5006\n"
            "           5          -1          -1\n");
}

// The blanks after a field are zeros under BZ, and TL counts from the
// position before it, both unlike gfortran.
TEST_F(ReadFormat, HugeWidths) {
  Result r = run({"CHARACTER*4 C", "C = '  12'",
                  "READ (C, '(I2147483647)', IOSTAT=I) J",
                  "READ (C, '(F2147483647.0)', IOSTAT=K) X",
                  "PRINT *, I, J, K, X",
                  "READ (C, '(BZ, I2000000000)', IOSTAT=I) J",
                  "READ (C, '(2147483647X, TL2147483644, I1)', IOSTAT=K) L",
                  "PRINT *, I, J, K, L",
                  "READ (C, '(2147483647X, 2147483647X, 2147483647X, I2)') I",
                  "PRINT *, I", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "           0          12           0   12.0000000    \n"
            "        5011          12           0           2\n           0\n");
}

TEST_F(ReadFormat, LongWidthOfACharacterItem) {
  Result r = run({"CHARACTER*3 C", "OPEN (10, FILE='a')",
                  "WRITE (10, '(A)') 'abcdefgh'", "REWIND 10",
                  "READ (10, '(A6)') C", "PRINT *, C", "REWIND 10",
                  "READ (10, '(A2147483647)') C", "PRINT *, C, '|'", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, " def\n fgh|\n");
}

// gfortran reads what lies after the array.
TEST_F(ReadFormat, EmptyInternalArray) {
  Result r = run({"CHARACTER*4 B(3)", "B(1) = '12'", "CALL S(B, 0)", "END",
                  "SUBROUTINE S(B, N)", "CHARACTER*4 B(N)",
                  "READ (B, '(I2)', IOSTAT=I) J", "PRINT *, I, J",
                  "READ (B, '()', IOSTAT=I)", "PRINT *, I", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "          -1           0\n          -1\n");
}

TEST_F(ReadFormat, InternalArrayOfAnExpressionBound) {
  Result r = run({"CHARACTER*4 B(5)", "DATA B / '1', '2', '3', '4', '5' /",
                  "CALL S(B, 2)", "END", "SUBROUTINE S(B, N)",
                  "CHARACTER*4 B(N)", "INTEGER J(3)",
                  "READ (B, '(I2)', IOSTAT=I) J(1), J(2)",
                  "PRINT *, I, J(1), J(2)", "READ (B, '(I2)', IOSTAT=I) J",
                  "PRINT *, I", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           0           1           2\n          -1\n");
}

TEST_F(ReadFormat, DollarKeepsTheRecordOpen) {
  Result r = run({"CHARACTER*3 C", "OPEN (10, FILE='a')",
                  "WRITE (10, '(A)') '123abc', 'xyz'", "REWIND 10",
                  "READ (10, '(I1, $)') I", "READ (10, '(I1, $)') J",
                  "READ (10, '(X, T3, A)') C", "PRINT *, I, J, C",
                  "READ (10, '(A5, $)', IOSTAT=K) C", "PRINT *, K, C", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           1           2 bc \n           0 xyz\n");
}

TEST_F(ReadFormat, ImpliedDosAndArrays) {
  Result r = run({"INTEGER A(2,3), N(3)", "CHARACTER*2 C(2)",
                  "OPEN (10, FILE='a')",
                  "WRITE (10, '(A)') '1 2 3 4 5 6 abcd', '2 7 8'", "REWIND 10",
                  "READ (10, '(6I2, 2A2)') ((A(I,J), I = 1, 2), J = 1, 3), C",
                  "READ (10, '(4I2)') K, (N(I), I = 1, K)",
                  "PRINT *, A, K, N(1), N(2), C", "REWIND 10",
                  "READ (10, '(6I2)') A", "PRINT *, A(2,3)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "           1           2           3           4           5"
            "           6           2           7           8 abcd\n"
            "           6\n");
}

TEST_F(ReadFormat, ErrorsEndTheProgram) {
  create("a", " x\n");
  struct Case {
    std::initializer_list<std::string> lines;
    const char* error;
  };
  for (const Case& c : std::initializer_list<Case>{
           {{"OPEN (10, FILE='a')", "READ (10, '(I2)') I", "END"},
            "line 2: ' x' is not an integer"},
           {{"OPEN (10, FILE='a')", "READ (10, '(//, I2)') I", "END"},
            "line 2: the file has no more records"},
           {{"OPEN (10, FILE='a')", "READ (10, '(F2.0)') I", "END"},
            "line 2: the edit descriptor F2.0 does not take an INTEGER item"},
           {{"OPEN (10, FILE='a')", "READ (10, '(I2)', END=10) X",
             "   10 END"},
            "line 2: the edit descriptor I2 does not take a REAL item"},
           {{"INTEGER*1 I", "CHARACTER*3 C", "C = '300'",
             "READ (C, '(I3)', END=10) I", "   10 END"},
            "line 4: the value '300' is too large for its item of 1 bytes"},
           {{"READ (*, '(I2)') I", "END"},
            "line 1: the file has no more records"}}) {
    Result r = run(c.lines);
    EXPECT_EQ(r.error, c.error);
    EXPECT_EQ(r.status, 70);
  }
}

// A field in the message is cut.
TEST_F(ReadFormat, LongWrongField) {
  create("a", std::string(1000, 'x') + "\n");
  EXPECT_EQ(run({"OPEN (10, FILE='a')", "READ (10, '(F1000.0)') X",
                 "END"}).error,
            "line 2: '" + std::string(40, 'x') + "...' is not a number");
}

} // namespace f77i
