#include <initializer_list>
#include <string>

#include <gtest/gtest.h>

#include <interp_fixture.h>

// COMMON blocks and initial values (ADR-049). What gfortran prints is in
// test/programs; here are the errors, the form of the data and its size.

namespace f77i {

using interp_test::compile;
using interp_test::Result;
using interp_test::run;
using parser_test::expect_linear_time;
using parser_test::source;

namespace {

struct ErrorCase {
  std::initializer_list<std::string> lines;
  const char* error;
};

void expect_errors(std::initializer_list<ErrorCase> cases, int status) {
  for (const ErrorCase& c : cases) {
    Result r = run(c.lines);
    EXPECT_EQ(r.error, c.error);
    EXPECT_EQ(r.status, status);
    EXPECT_EQ(r.out, "");
  }
}

// the listing up to the first instruction
std::string storage_listing(std::initializer_list<std::string> lines) {
  std::ostringstream out;
  Chunk chunk = compile(source(lines));
  Disassembler(chunk).print(out);
  return out.str().substr(0, out.str().find("\n000000") + 1);
}

// each(i) for i of 1 to count
template <typename F>
std::string joined(int count, F each) {
  std::string out;
  for (int i = 1; i <= count; ++i)
    out += each(std::to_string(i));
  return out;
}

} // namespace

TEST(Data, Listing) {
  EXPECT_EQ(storage_listing({"COMMON /B/ I, A(3), C",
                             "CHARACTER*2 C",
                             "DIMENSION V(30), Q(40)",
                             "INTEGER N(20)",
                             "DATA I /7/, C /'xy'/, Q /1.5, 39*0/",
                             "DATA (V(I), I = 1, 30, 3) /10*2.5/",
                             "DATA (N(I), I = 1, 9) /1,2,3,4,5,6,7,8,9/",
                             "COMMON D",
                             "PRINT *, V(1), N(1), A(2), D, Q(1), C",
                             "END"}),
            "storage 388 bytes, stack 2 slots\n"
            "       0  V (120 bytes)\n"
            "     120  N (80 bytes)\n"
            "     200  /B/ (18 bytes)\n"
            "     224  // (4 bytes)\n"
            "     228  Q (160 bytes)\n"
            "    data      120  1, 2, 3, 4, 5, 6, 7, 8, ... (9 values) ; N\n"
            "    data        0  10*2.5 step 12 ; V\n"
            "    data      228  1.5 ; Q\n"
            "    data      216  2*' ' ; /B/+16\n"
            "    data      216  'xy' ; /B/+16\n"
            "    data      200  7 ; /B/\n");
}

TEST(Data, CompileErrors) {
  expect_errors({
      // gfortran keeps the values of one of the units
      {{"COMMON /B/ I, A(3)", "DATA I /1/", "CALL S", "END", "SUBROUTINE S",
        "COMMON /B/ I", "DATA I /2/", "END"},
       "line 7: the COMMON block '/B/' has other initial values at line 2"},
      // gfortran: Rank mismatch in array reference
      {{"DIMENSION A(2,2)", "DATA A(1) /1.0/", "END"},
       "line 2: the array 'A' has 2 dimensions"},
      {{"DIMENSION A(2,2)", "DATA (A(I), I = 1, 2) /2*1.0/", "PRINT *, A",
        "END"},
       "line 2: the array 'A' has 2 dimensions"},
      {{"DIMENSION A(9)", "DATA (A(MOD(I,9)+1), I = 1, 9) /9*1/",
        "PRINT *, A", "END"},
       "line 2: a reference to the function 'MOD' in a DATA list is not "
       "supported yet"},
      {{"COMMON /B/ X", "REAL*16 X", "PRINT *, X", "END"},
       "line 3: the type REAL*16 is not supported yet"},
      {{"COMMON /B/ A(1000000000), B(1000000000)", "A(1) = 1", "END"},
       "line 1: the storage of the COMMON block '/B/' exceeds the limit of "
       "4294967295 bytes for a program"},
      {{"COMMON /B/ A(1000000000)", "A(1) = 1", "CALL S", "END",
        "SUBROUTINE S", "COMMON /C/ A(100000000)", "A(1) = 1", "END"},
       "line 7: the storage of '/C/' exceeds the limit of 4294967295 bytes "
       "for a program"},
  }, 1);
}

// The parser expands an implied DO only within a budget (ADR-023): beyond
// that the compiler finds what is wrong.
TEST(Data, ErrorsBeyondTheParsersBudget) {
  std::string list = "DATA ((A(I,J), I = 1, 1 + J/30000),\n"
                     "     &J = 1, 30000) ";
  auto program = [](const std::string& data) {
    return source({"INTEGER A(2,30000)", data, "PRINT *, A(1,1)", "END"});
  };
  EXPECT_EQ(run(program(list + "/30001*1/")).out, "           1\n");
  EXPECT_EQ(run(program(list + "/30000*1/")).error,
            "line 2: DATA statement has more variables than values");
  EXPECT_EQ(run(program(list + "/30002*1/")).error,
            "line 2: DATA statement has more values than variables");
  EXPECT_EQ(run(program(list + "/30000*1, 3.0E10/")).error,
            "line 2: DATA value exceeds the range of INTEGER");
  EXPECT_EQ(run(program(list + "/30000*1, 'A'/")).error,
            "line 2: incompatible types in DATA statement: CHARACTER value "
            "for INTEGER variable");
  EXPECT_EQ(run(program("DATA ((A(I + J/15001 - J/15002,J), I = 2, 2),\n"
                        "     &J = 1, 30000) /30000*1/")).error,
            "line 2: the subscript 3 of 'A' in a DATA list is outside 1:2");
}

// The same values in several units, as from an INCLUDE file, are fine.
TEST(Data, OneBlockInitializedAlikeTwice) {
  EXPECT_EQ(run({"COMMON /B/ I, A(3)", "DATA I /5/", "CALL S", "END",
                 "SUBROUTINE S", "COMMON /B/ I", "DATA I /5/", "PRINT *, I",
                 "END"}).out,
            "           5\n");
}

// A subscript is checked against the array, an argument may go on to the
// end of the block.
TEST(Data, BoundsInCommon) {
  Result r = run({"COMMON /B/ A(3), B(3)", "I = 4", "PRINT *, A(I)", "END"});
  EXPECT_EQ(r.error, "line 3: subscript 4 of dimension 1 of the array 'A' is "
                     "outside its bounds 1:3");
  EXPECT_EQ(r.status, 70);
  EXPECT_EQ(run({"COMMON /B/ I(3), J(3)", "J(3) = 9", "CALL S(I(2))", "END",
                 "SUBROUTINE S(K)", "DIMENSION K(5)", "PRINT *, K(5)",
                 "END"}).out,
            "           9\n");
  EXPECT_EQ(run({"COMMON /B/ A(3), B(3)", "CALL S(A(2))", "END",
                 "SUBROUTINE S(X)", "REAL X(6)", "PRINT *, X", "END"}).error,
            "line 6: an element of the array 'X' is outside its actual "
            "argument of 20 bytes (in 'S', called at line 2)");
}

// SAVE changes nothing: all variables keep their values.
TEST(Data, Save) {
  for (const char* save : {"SAVE", "SAVE N, /B/", "SAVE /B/, N, A"})
    EXPECT_EQ(run({"CALL S", "CALL S", "END", "SUBROUTINE S", "COMMON /B/ K",
                   "DIMENSION A(2)", save, "DATA N /3/", "N = N + 1",
                   "K = K + N", "A(2) = K", "PRINT *, N, K", "END"}).out,
              "           4           4\n           5           9\n")
        << save;
}

// What only units outside the program need is not looked at.
TEST(Data, UnusedUnitsAndNames) {
  Result r = run({"COMMON /B/ I, J", "DATA K /3/", "PRINT *, I, J", "END",
                  "SUBROUTINE S", "COMMON /B/ I, J", "REAL*16 R",
                  "EQUIVALENCE (X, Y)",
                  "DATA I /5/, R /1.0/, X /1.0/", "READ *, X", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           5           0\n");
}

TEST(Data, ZerosAndRepeatsTakeNoSpace) {
  Chunk zeros = compile(source({"DIMENSION A(1000000)", "COMMON /B/ B(99)",
                                "DATA A /1000000*0.0/, B /99*0.0/",
                                "PRINT *, A(1), B(1)", "END"}));
  EXPECT_TRUE(zeros.initials.empty());
  Chunk ones = compile(source({"DIMENSION A(1000000), B(1000000)",
                               "DATA A /1000000*1.0/",
                               "DATA (B(I), I = 1000000, 2, -2) /500000*2/",
                               "PRINT *, A(1), B(2)", "END"}));
  EXPECT_EQ(ones.initials.size(), 2U);
  EXPECT_EQ(ones.data.size(), 8U);
  // zeros over other values are needed
  EXPECT_EQ(run({"INTEGER A(3)", "DATA A /3*0/", "DATA A /3*7/",
                 "PRINT *, A", "END"}).out,
            "           0           0           0\n");
}

// An implied DO that writes the same elements again adds nothing.
TEST(Data, RepeatedElementsTakeNoSpace) {
  Chunk chunk = compile(source({"DIMENSION A(5), B(5)",
                                "DATA (A(1), I = 1, 100000) /100000*1/",
                                "DATA (B(1), B(3), I = 1, 9999) /19998*2/",
                                "PRINT *, A(1), B(3)", "END"}));
  EXPECT_EQ(chunk.initials.size(), 2U);
  EXPECT_EQ(chunk.data.size(), 8U);
}

TEST(Data, Limits) {
  expect_errors({
      {{"DIMENSION A(9)", "DATA ((A(I), I = 1, 0), J = 1, 2000000000) /0*1/",
        "PRINT *, A", "END"},
       "line 2: the implied DOs in DATA take more than 200000000 steps"},
      {{"COMMON /B/ C(9)", "CHARACTER*4 C",
        "DATA (C(1)(1:1), C(4)(1:1), I = 1, 9000000)\n     &/18000000*'A'/",
        "PRINT *, C(1)", "END"},
       "line 3: the values in DATA are too scattered: more than 4000000 "
       "pieces"},
  }, 1);
  // a trip of (A(I), ...) takes two steps
  Result r = run({"DIMENSION A(3000000)",
                  "DATA (A(I), I = 1, 3000000) /1500000*1.0, 1500000*2.0/",
                  "PRINT *, A(1500000), A(1500001)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "   1.00000000       2.00000000    \n");
  std::string values;
  for (int i = 0; i < 30; ++i)
    values += std::string(i == 0 ? "" : ",") + (i % 2 == 0 ? "'A'" : "'B'");
  r = run(source({"CHARACTER*9000000 C(30)", "DATA C /"}) + "     &" +
          values.substr(0, 60) + "\n     &" + values.substr(60) + "/\n" +
          source({"PRINT *, C(1)(1:1)", "END"}));
  EXPECT_EQ(r.error, "line 2: the different values in DATA take more than "
                     "268435456 bytes");
}

TEST(Data, SizeIsLinear) {
  auto expect_linear = [](auto program, int n, const char* what) {
    std::string small = program(n);
    std::string large = program(4 * n);
    Chunk one = compile(small);
    Chunk four = compile(large);
    EXPECT_LT(four.initials.size(), 5 * one.initials.size() + 9) << what;
    EXPECT_LT(four.data.size(), 5 * one.data.size() + 99) << what;
    expect_linear_time([&] { compile(small); }, [&] { compile(large); },
                       what);
  };
  expect_linear([](int n) {
    return "      COMMON /B/ N0\n" +
           joined(n, [](const std::string& i) {
             return "      COMMON /B/ N" + i + "\n      DATA N" + i + " /" +
                    i + "/\n";
           }) +
           joined(n, [](const std::string& i) {
             return "      N0 = N" + i + "\n";
           }) + "      END\n";
  }, 500, "variables of a block");
  expect_linear([](int n) {
    return joined(n, [](const std::string& i) {
             return "      COMMON /B" + i + "/ N" + i + "\n";
           }) +
           joined(n, [](const std::string& i) {
             return "      N" + i + " = 1\n";
           }) + "      END\n" +
           joined(n, [](const std::string& i) {
             return "      BLOCK DATA D" + i + "\n      COMMON /B" + i +
                    "/ K\n      DATA K /1/\n      END\n";
           });
  }, 300, "blocks and BLOCK DATA units");
  expect_linear([](int n) {
    return "      COMMON /B/ K(9)\n" +
           joined(n, [](const std::string& i) {
             return "      CALL S" + i + "\n";
           }) + "      END\n" +
           joined(n, [](const std::string& i) {
             return "      SUBROUTINE S" + i +
                    "\n      COMMON /B/ K(9)\n      K(2) = 1\n      END\n";
           });
  }, 300, "units with one block");
  expect_linear([](int n) {
    std::string count = std::to_string(n);
    return "      DIMENSION K(" + count + ")\n      DATA (K(I), I = 1, " +
           count + ") / 1" +
           joined(n - 1, [](const std::string& i) {
             return "\n     &, " + i;
           }) + "/\n      PRINT *, K(1)\n      END\n";
  }, 1000, "values");
  expect_linear([](int n) {
    std::string count = std::to_string(n);
    return "      DIMENSION K(" + count + ",9)\n      DATA ((K(I,J), J = 1, "
           "9), I = 1, " + count + ") /" + std::to_string(9 * n) +
           "*3/\n      PRINT *, K(1,1)\n      END\n";
  }, 1000, "an implied DO");
}

} // namespace f77i
