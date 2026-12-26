#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <random>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <array_layout.h>
#include <interp_fixture.h>

// Array sections (ADR-061). What programs print is in test/programs
// (array_sections, section_arguments, section_data, section_io); here are
// the errors, the code, and what gfortran does not give a value for.

namespace f77i {

namespace {

using interp_test::disassembly;
using interp_test::Result;
using interp_test::run;

const char* const DECLARATIONS =
    "      INTEGER A(9), B(3), M(3,4), K\n"
    "      INTEGER*8 L\n"
    "      LOGICAL T(6)\n"
    "      CHARACTER*5 C(4), W\n"
    "      DATA A, B, M /24*1/, K /0/, L /9223372036854775807_8/\n";

// what run gives, also for what the parser refuses
Result run_source(const std::string& text) {
  try {
    return run(text);
  } catch (const syntax_error& e) {
    return Result{.error = e.what(), .status = 1};
  }
}

Result run_lines(std::initializer_list<std::string> lines) {
  return run_source(parser_test::source(lines));
}

Result run_statements(const std::string& statements) {
  return run_source(DECLARATIONS + statements +
                    "    5 CONTINUE\n      END\n");
}

struct Case {
  std::string statement;
  std::string error;
};

const std::int64_t LARGEST = INT64_MAX;

} // namespace

TEST(ArraySection, CompileErrors) {
  for (const Case& c : std::initializer_list<Case>{
      {"PRINT *, M(:)", "the array 'M' has 2 dimensions"},
      {"PRINT *, A(1:3,1)", "the array 'A' has 1 dimensions"},
      {"A(1:3) = A(1:4)",
       "the shapes of a section of 'A' and a section of 'A' differ: 3 and 4 "
       "elements in dimension 1"},
      {"A(1:2) = B",
       "the shapes of a section of 'A' and 'B' differ: 2 and 3 elements in "
       "dimension 1"},
      {"PRINT *, MOD(A(1:3), B(1:2))",
       "the shapes of a section of 'A' and a section of 'B' differ: 3 and 2 "
       "elements in dimension 1"},
      {"PRINT *, SUM(A(1:2), MASK=T(1:3))",
       "the shapes of a section of 'A' and a section of 'T' differ: 2 and 3 "
       "elements in dimension 1"},
      {"PRINT *, A(0:3)",
       "subscript 0 of dimension 1 of the array 'A' is outside its bounds "
       "1:9"},
      {"PRINT *, A(3:10)",
       "subscript 10 of dimension 1 of the array 'A' is outside its bounds "
       "1:9"},
      {"PRINT *, A(1:9:0)",
       "the stride of dimension 1 of a section of the array 'A' is zero"},
      {"PRINT *, A(9:8:0)",
       "the stride of dimension 1 of a section of the array 'A' is zero"},
      {"PRINT *, A('a':3)", "cannot convert CHARACTER*1 to INTEGER*8"},
      {"PRINT *, A(B:3)",
       "the array 'B' without subscripts where a scalar is needed"},
      {"PRINT *, A(B(1:2))", "an array as a subscript is not supported yet"},
      {"PRINT *, M(A(1:1),1)",
       "an array as a subscript is not supported yet"},
      {"PRINT *, K(1:2)", "substring of a non-CHARACTER value"},
      {"A(1:3)(1:1) = 1", "substring of a non-CHARACTER value"},
      {"PRINT *, C(1:2)(0:1)", "substring start index 0 is less than one"},
      {"PRINT *, C(1:2)(2:6)",
       "substring end index 6 exceeds the length 5 of the string"},
      {"PRINT *, W(1:2)(1:1)", "unexpected '('"},
      {"PRINT *, C(1:2)(1:1)(1:1)", "unexpected '('"},
      {"PRINT *, A(1:2:3:4)", "expected ')', found ':'"},
      {"PRINT *, A(1::)", "expected the stride of an array section"},
      {"PRINT *, A(1:2", "expected ')', found end of statement"},
      // where a scalar is needed
      {"K = A(1:1)", "a section of 'A' where a scalar is needed"},
      {"IF (A(1:2) .EQ. 1) K = 1",
       "a section of 'A' where a scalar is needed"},
      {"DO 5 I = 1, A(1:2)", "a section of 'A' where a scalar is needed"},
      {"GO TO (5, 5), A(1:2)", "a section of 'A' where a scalar is needed"},
      {"OPEN (A(1:1))", "UNIT must be a scalar, not an array section"},
      {"WRITE (A(1:2), *) K",
       "UNIT must be a scalar, not an array section"},
      {"WRITE (*, '(I3)', IOSTAT=A(1:1)) K",
       "IOSTAT= must be a scalar, not an array section"},
      {"ASSIGN 5 TO A(1:1)",
       "ASSIGN needs a scalar default INTEGER variable, not 'A'"},
      {"READ *, (A(1:2))",
       "READ item must be a variable, array element, substring, array or "
       "implied DO list"},
  }) {
    Result r = run_statements("      " + c.statement + "\n");
    EXPECT_EQ(r.status, 1) << c.statement;
    EXPECT_EQ(r.error, "line 6: " + c.error) << c.statement;
  }
}

TEST(ArraySection, ErrorsAtRunTime) {
  for (const Case& c : std::initializer_list<Case>{
      {"PRINT *, A(K:3)",
       "subscript 0 of dimension 1 of the array 'A' is outside its bounds "
       "1:9"},
      {"PRINT *, A(9:K+8:-K-1), A(K+7:12:K+3)",
       "subscript 10 of dimension 1 of the array 'A' is outside its bounds "
       "1:9"},
      {"PRINT *, M(K,:)",
       "subscript 0 of dimension 1 of the array 'M' is outside its bounds "
       "1:3"},
      {"PRINT *, A(1:9:K)",
       "the stride of dimension 1 of a section of the array 'A' is zero"},
      {"A(1:K+2) = A(1:K+3)",
       "the shapes of a section of 'A' and a section of 'A' differ: 2 and 3 "
       "elements in dimension 1"},
      {"A(:K+4) = M(1,2:)",
       "the shapes of a section of 'A' and a section of 'M' differ: 4 and 3 "
       "elements in dimension 1"},
      {"PRINT *, C(1:2)(1:K+6)",
       "the substring (1:6) of 'C' is outside its 5 characters"},
      {"PRINT *, (A(I:I+1), I = 8, 10)",
       "subscript 10 of dimension 1 of the array 'A' is outside its bounds "
       "1:9"},
      {"PRINT *, LEN(C(3:2)(-L:L))",
       "the length 18446744073709551615 of a substring of 'C' is too large"},
      // as with any element
      {"PRINT *, M(4,2:1)",
       "subscript 4 of dimension 1 of the array 'M' is outside its bounds "
       "1:3"},
      // no address and no size overflows
      {"PRINT *, A(-L-1:L)",
       "a section of the array 'A' has too many elements"},
      {"PRINT *, A(-L:L:L)",
       "subscript -9223372036854775807 of dimension 1 of the array 'A' is "
       "outside its bounds 1:9"},
      {"PRINT *, A(5:-L-1:-L+3)",
       "subscript -9223372036854775799 of dimension 1 of the array 'A' is "
       "outside its bounds 1:9"},
  }) {
    Result r = run_statements("      " + c.statement + "\n");
    EXPECT_EQ(r.status, 70) << c.statement;
    EXPECT_EQ(r.error, "line 6: " + c.error) << c.statement;
  }
}

// Only the subscripts of elements count, as with gfortran -fcheck=bounds.
TEST(ArraySection, BoundsWithoutElements) {
  Result r = run_statements(
      "      PRINT *, A(20:10), A(0:-5), A(12:20:-1), A(K:K-1)\n"
      "      PRINT *, SIZE(A(L:-L)), A(1:15:20), SIZE(A(1:L:L))\n");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "\n           0           1           1\n");
}

TEST(ArraySection, AssumedSize) {
  auto called = [](const std::string& statement) {
    return run({"INTEGER A(12)", "A = 3", "CALL S(A, A, 3)", "END",
                "SUBROUTINE S(A, B, N)", "INTEGER A(*), B(N,*)",
                "INTEGER*8 L", "L = 4611686018427387905_8", statement,
                "END"});
  };
  const std::string bound =
      "line 9: the last dimension of a section of the assumed-size array ";
  EXPECT_EQ(called("PRINT *, A(3:)").error,
            bound + "'A' needs an upper bound");
  EXPECT_EQ(called("PRINT *, B(1,:)").error,
            bound + "'B' needs an upper bound");
  EXPECT_EQ(called("PRINT *, SUM(B(:,2:4)), SUM(A(12:1:-1))").out,
            "          27          36\n");
  for (const char* section : {"A(11:13)", "B(:,4:5)", "A(1:L)", "A(L:L)",
                              "A(L:1:1-L)"}) {
    Result r = called(std::string("PRINT *, ") + section);
    EXPECT_EQ(r.error,
              std::string("line 9: an element of the array '") + section[0] +
              "' is outside its actual argument of 48 bytes (in 'S', called "
              "at line 3)") << section;
  }
}

// What a call changed in a section with gaps comes back when it returns, not
// after an error or STOP, and of an actual argument in parentheses never.
TEST(ArraySection, CopiedBack) {
  auto called = [](const std::string& call, const std::string& last) {
    return run({"INTEGER A(5)", "COMMON A", "A = 1", call, "PRINT *, A",
                "END", "SUBROUTINE S(X, *)", "INTEGER X(3), A(5)",
                "COMMON A", "X = 7", "PRINT *, A(1)", last, "END"});
  };
  const std::string before = "           1\n";
  EXPECT_EQ(called("CALL S(A(::2), *10)\n   10 CONTINUE", "RETURN 1").out,
            before + "           7           1           7           1"
            "           7\n");
  EXPECT_EQ(called("CALL S(A(5:1:-2), *10)\n   10 CONTINUE", "RETURN").out,
            before + "           7           1           7           1"
            "           7\n");
  EXPECT_EQ(called("CALL S((A(::2)), *10)\n   10 CONTINUE", "RETURN").out,
            before + "           1           1           1           1"
            "           1\n");
  Result r = called("CALL S(A(::2), *10)\n   10 CONTINUE", "STOP");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, before);
  r = called("CALL S(A(::2), *10)\n   10 CONTINUE", "X(A(2)-1) = 1");
  EXPECT_EQ(r.status, 70);
  EXPECT_EQ(r.out, before);
}

// gfortran copies them back at the end of the statement.
TEST(ArraySection, CopiedBackAfterTheCall) {
  EXPECT_EQ(run({"INTEGER M(2,3), F", "M = 1",
                 "PRINT *, F(M(1,:)) + M(1,1)", "END",
                 "INTEGER FUNCTION F(X)", "INTEGER X(3)", "X = 5", "F = 0",
                 "END"}).out,
            "           5\n");
}

// The copy has the elements of the section and no more.
TEST(ArraySection, CopyIsNotLonger) {
  Result r = run({"INTEGER A(9)", "A = 1", "CALL S(A(3:7:2))", "END",
                  "SUBROUTINE S(X)", "INTEGER X(5)", "K = 4",
                  "PRINT *, X(K)", "END"});
  EXPECT_EQ(r.status, 70);
  EXPECT_NE(r.error.find("outside its actual argument of 12 bytes"),
            std::string::npos) << r.error;
}

TEST(ArraySection, Statements) {
  EXPECT_EQ(run_lines({"INTEGER A(3)", "F(X) = X + 1", "PRINT *, F(A(1:2))",
                 "END"}).error,
            "line 3: argument 'X' of statement function 'F' must be a "
            "scalar, not an array section");
  // in a statement function, with its arguments as bounds
  EXPECT_EQ(run_lines({"INTEGER A(4), G", "DATA A /1, 2, 3, 4/",
                 "G(I) = SUM(A(I:4))", "PRINT *, G(1), G(3), G(5)",
                 "END"}).out,
            "          10           7           0\n");
}

// A copy only where the elements do not follow each other, or where the
// target needs one.
TEST(ArraySection, Code) {
  auto code = [](const std::string& statement) {
    return disassembly({"INTEGER A(9), B(3), M(3,4)", "COMMON A, B, M",
                        statement, "END", "SUBROUTINE S(X)", "END"});
  };
  auto has = [](const std::string& text, const std::string& name) {
    return text.find("  " + name) != std::string::npos;
  };
  EXPECT_EQ(disassembly({"INTEGER A(9), B(3)", "COMMON A, B", "A(2:4) = B",
                         "END"}),
            "000000     3  CONST_I      2\n"
            "000002     |  CONST_I      4\n"
            "000004     |  SECTION      1 0 (first:last) ; a section of 'A'\n"
            "000011     |  COPY         1 2 ; a section of 'A' = B\n"
            "000014     |  HALT\n");
  std::string text = code("M(2,:) = 0");
  EXPECT_TRUE(has(text, "SECTION "));
  EXPECT_TRUE(has(text, "SECTION_AT "));
  EXPECT_TRUE(has(text, "FILL "));
  text = code("CALL S(A(::2))");
  EXPECT_TRUE(has(text, "GATHER "));
  EXPECT_TRUE(has(text, "SCATTER "));
  for (const char* call : {"CALL S(A(2:4))", "CALL S(M(:,2:3))",
                           "CALL S(M(1:2,3))"}) {
    text = code(call);
    EXPECT_FALSE(has(text, "GATHER ")) << call;
    EXPECT_FALSE(has(text, "SCATTER ")) << call;
  }
}

TEST(ArraySection, ConstantInquiriesInRange) {
  EXPECT_EQ(run_lines({"REAL X(5)", "PRINT *, SIZE(SPREAD(X,1,2147483647))",
                 "END"}).status, 1);
  EXPECT_NE(run_lines({"REAL X(5)", "PRINT *, SIZE(SPREAD(X,1,2147483647))",
                 "END"}).error.find("exceeds the range of INTEGER*4"),
            std::string::npos);
  EXPECT_EQ(run_lines({"REAL X(5)",
                 "PRINT *, SIZE(SPREAD(X,1,2147483647),KIND=8)", "END"}).out,
            "          10737418235\n");
  for (const char* inquiry : {"SIZE(X,KIND=1)", "SHAPE(X,KIND=1)"}) {
    Result r = run_lines({"REAL X(200)", std::string("PRINT *, ") + inquiry,
                          "END"});
    EXPECT_EQ(r.status, 1) << inquiry;
  }
}

TEST(ArraySection, DataErrors) {
  for (const Case& c : std::initializer_list<Case>{
      {"DATA A(1:2) /1, 2, 3/",
       "DATA statement has more values than variables"},
      {"DATA A(1:9:2) /4*1/",
       "DATA statement has more variables than values"},
  })
    EXPECT_EQ(run_lines({"INTEGER A(9)", c.statement, "END"}).error,
              "line 2: " + c.error) << c.statement;
  for (const char* data : {"A(1:10) /10*1/", "A(0:1) /2*1/",
                           "A(1:9:0) /1/", "A(1:2,1) /2*1/",
                           "(A(I:I+1), I = 8, 9) /4*1/",
                           "A(N:3) /3*1/"}) {
    Result r = run_lines({"INTEGER A(9)", std::string("DATA ") + data, "END"});
    EXPECT_EQ(r.status, 1) << data;
    EXPECT_EQ(r.error.substr(0, 8), "line 2: ") << data << r.error;
  }
}

// What the parser leaves to the compiler: subscripts it cannot fold, and
// implied DOs beyond its budget (Data.ErrorsBeyondTheParsersBudget).
TEST(ArraySection, DataErrorsOfTheCompiler) {
  auto error_of = [](const std::string& data) {
    return run_lines({"INTEGER A(9)", "INTEGER*1 B(500000000)", data,
                      "PRINT *, A(1), B(1)", "END"}).error;
  };
  // REAL subscripts are truncated; gfortran takes none with the variable of
  // an implied DO in a section
  EXPECT_EQ(error_of("DATA (A(I*1.0), I = 1, 3) /3*1/"), "");
  EXPECT_EQ(error_of("DATA (A(1:I*1.0), I = 1, 1) /1/"), "");
  EXPECT_EQ(error_of("DATA (A(I*4.0), I = 1, 3) /3*1/"),
            "line 3: the subscript 12 of 'A' in a DATA list is outside 1:9");
  EXPECT_EQ(error_of("DATA (A(I/(I - 1.0)), I = 1, 3) /3*1/"),
            "line 3: a constant expression has the value Infinity");
  EXPECT_EQ(error_of("DATA (A(2:1:30000-I), I = 1, 40000), A(1) /1/"),
            "line 3: the stride of a section in a DATA list is zero");
  // the parser checks the first and the last trip
  EXPECT_EQ(error_of("DATA (A(9:9+I/25001-I/25002), I = 1, 40000)\n"
                     "     &/40001*1/"),
            "line 3: the subscript 10 of 'A' in a DATA list is outside 1:9");
  EXPECT_EQ(error_of("DATA B(1:500000000:2) /250000000*1/"),
            "line 3: the sections in DATA take more than 200000000 steps");
}

// gfortran has garbage or the last value in some of these records, reads
// zeros, or refuses the format.
TEST(ArraySection, InternalFilesWhereGfortranIsWrong) {
  auto written = [](const std::string& statement) {
    return run_lines({"CHARACTER*4 C(3)", "INTEGER I(2)", "C = '....'",
                      "I = 7", statement, "PRINT '(3A,I3,2I2)', C, K, I",
                      "END"}).out;
  };
  EXPECT_EQ(written("WRITE (C(1:2), '(I2)', IOSTAT=K) 1, 3, 5"),
            " 1   3  .... -1 7 7\n");
  EXPECT_EQ(written("WRITE (C(1:3:2), '(I2)', IOSTAT=K) 1, 3, 5"),
            " 1  .... 3   -1 7 7\n");
  EXPECT_EQ(written("WRITE (C(1:3)(4:4), '(I1)', IOSTAT=K) 1"),
            "...1........  0 7 7\n");
  EXPECT_EQ(written("READ (C(3:2), '(I2)', IOSTAT=K) I"),
            "............ -1 7 7\n");
  EXPECT_EQ(written("READ (C(3:2), *, IOSTAT=K) I"),
            "............ -1 7 7\n");
  EXPECT_EQ(run_lines({"CHARACTER*4 C(2)", "C(1) = '(I'", "C(2) = '5)'",
                       "PRINT C(1:2)(1:2), 7", "END"}).out,
            "    7\n");
}

// REAL subscripts are truncated; they were read as the digits before the
// first letter.
TEST(ArraySection, RealSubscriptsInData) {
  EXPECT_EQ(run_lines({"INTEGER A(4)", "DATA A(2.5) /7/, A(3.2:4.9) /8, 9/",
                 "PRINT *, A", "END"}).out,
            "           0           7           8           9\n");
}

// Long expressions stay linear, with one loop over the elements.
TEST(ArraySection, ManySections) {
  std::string sum = "A(3:1:-1)";
  for (int i = 1; i < 5000; ++i) sum += "\n     &+A(3:1:-1)";
  Result r = run("      INTEGER A(9)\n      A = 1\n      A(1:3) = " + sum +
                 "\n      PRINT *, A(1:4)\n      END\n");
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "        5000        5000        5000           1\n");
}

TEST(ArrayLayout, SubscriptCount) {
  struct Count {
    std::int64_t first, last, step;
    std::uint64_t count;
  };
  for (const Count& c : std::initializer_list<Count>{
      {1, 3, 1, 3}, {1, 3, 2, 2}, {1, 4, 2, 2}, {3, 1, -1, 3},
      {1, 3, -1, 0}, {3, 1, 1, 0}, {5, 5, 9, 1}, {5, 5, -9, 1},
      {1, LARGEST, LARGEST, 1}, {-LARGEST, LARGEST, LARGEST, 3},
      {LARGEST, -LARGEST - 1, -LARGEST - 1, 2},
      {-LARGEST - 1, LARGEST, 1, UINT64_MAX},
      {-LARGEST, LARGEST, 1, UINT64_MAX},
  })
    EXPECT_EQ(subscript_count(c.first, c.last, c.step), c.count)
        << c.first << ":" << c.last << ":" << c.step;
}

// For any two sections of one array, storing one element after the other
// gives what a copy of all of them gives, if stores_apart says so; and
// move_elements copies those that are apart.
TEST(ArrayLayout, StoresApart) {
  std::mt19937 random(1);
  auto pick = [&](int from, int to) {
    return from + static_cast<int>(random() % (to - from + 1));
  };
  int apart = 0;
  for (int round = 0; round < 20000; ++round) {
    ArrayDim to_dims[2];
    ArrayDim from_dims[2];
    auto rank = static_cast<std::uint32_t>(pick(1, 2));
    // rows of 6 elements
    const int along[2] = {1, 6};
    int first[2] = {0, 0};
    for (std::uint32_t i = 0; i < rank; ++i) {
      int n = pick(1, 3);
      for (int k = 0; k < 2; ++k) {
        int step = pick(1, 2) * (pick(0, 1) != 0 ? 1 : -1);
        int span = (n - 1) * (step < 0 ? -step : step);
        int start = pick(0, 5 - span) + (step < 0 ? span : 0);
        first[k] += start * along[i];
        (k == 0 ? to_dims : from_dims)[i] = ArrayDim{
            1, n, static_cast<Slot>(n),
            static_cast<Slot>(static_cast<std::int64_t>(step * along[i]))};
      }
    }
    std::vector<char> text(36);
    for (std::size_t i = 0; i < text.size(); ++i)
      text[i] = static_cast<char>(i);
    std::vector<char> expected = text;
    std::vector<char> stored = text;
    auto base = reinterpret_cast<std::uintptr_t>(stored.data());
    Layout to{base + static_cast<Slot>(first[0]), to_dims};
    Layout from{base + static_cast<Slot>(first[1]), from_dims};
    ElementPlaces target{to.address, to_dims, rank};
    ElementPlaces source{from.address, from_dims, rank};
    std::uint64_t count = 1;
    for (std::uint32_t i = 0; i < rank; ++i) count *= to_dims[i].extent;
    for (std::uint64_t i = 0; i < count; ++i)
      expected[target.at(i) - base] = text[source.at(i) - base];
    if (stores_apart(to, 1, from, 1, to_dims, rank)) {
      ++apart;
      move_elements(to, from, to_dims, rank, 1);
      EXPECT_EQ(stored, expected) << round;
    }
  }
  // most of those that need no copy are found
  EXPECT_GT(apart, 5000);
}

} // namespace f77i
