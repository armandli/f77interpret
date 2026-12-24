#include <cstddef>
#include <cstdint>

#include <limits>
#include <sstream>
#include <string>

#include <gtest/gtest.h>

#include <list_output.h>

// List-directed output items; the expected bytes are gfortran's.

namespace f77i {

namespace {

template <typename Write>
std::string record(Write write) {
  std::ostringstream out;
  ListOutput list(out);
  list.begin();
  write(list);
  list.end();
  list.flush();
  return out.str();
}

std::string real(double value) {
  return record([=](ListOutput& list) { list.real(value); });
}

std::string real(float value) {
  return record([=](ListOutput& list) { list.real(value); });
}

template <typename Real>
std::string complex(Real re, Real im) {
  return record([=](ListOutput& list) {
    list.complex(Complex<Real>{re, im});
  });
}

} // namespace

TEST(ListOutput, IntegerWidthByKind) {
  auto integer = [](std::int64_t value, std::size_t size) {
    return record([=](ListOutput& list) { list.integer(value, size); });
  };
  EXPECT_EQ(integer(-128, 1), " -128\n");
  EXPECT_EQ(integer(5, 2), "      5\n");
  EXPECT_EQ(integer(-2147483648, 4), " -2147483648\n");
  EXPECT_EQ(integer(123, 8), "                  123\n");
  EXPECT_EQ(integer(std::numeric_limits<std::int64_t>::min(), 8),
            " -9223372036854775808\n");
}

TEST(ListOutput, Real4) {
  EXPECT_EQ(real(0.0F), "   0.00000000    \n");
  EXPECT_EQ(real(-0.0F), "  -0.00000000    \n");
  EXPECT_EQ(real(0.1F), "  0.100000001    \n");
  EXPECT_EQ(real(0.09999999F), "   9.99999866E-02\n");
  EXPECT_EQ(real(1.5F), "   1.50000000    \n");
  EXPECT_EQ(real(1.0E8F), "   100000000.    \n");
  EXPECT_EQ(real(1.0E9F), "   1.00000000E+09\n");
  EXPECT_EQ(real(-1.0E-10F), "  -1.00000001E-10\n");
  EXPECT_EQ(real(std::numeric_limits<float>::infinity()),
            "         Infinity\n");
  EXPECT_EQ(real(std::numeric_limits<float>::quiet_NaN()),
            "              NaN\n");
}

TEST(ListOutput, Real8) {
  EXPECT_EQ(real(0.0), "   0.0000000000000000     \n");
  EXPECT_EQ(real(0.1), "  0.10000000000000001     \n");
  EXPECT_EQ(real(1.0E16), "   10000000000000000.     \n");
  EXPECT_EQ(real(1.0E17), "   1.0000000000000000E+017\n");
  EXPECT_EQ(real(-1.0E-300), "  -1.0000000000000000E-300\n");
  EXPECT_EQ(real(-std::numeric_limits<double>::infinity()),
            "                 -Infinity\n");
}

// The E form has one digit more than a REAL's, and no blanks follow F.
TEST(ListOutput, ComplexValues) {
  EXPECT_EQ(complex(1.0F, -2.0F),
            "            (1.00000000,-2.00000000)\n");
  EXPECT_EQ(complex(1.0E10F, -1.0E-5F),
            "  (1.000000000E+10,-9.999999747E-06)\n");
  EXPECT_EQ(complex(0.1, 1.0E17),
            "        (0.10000000000000001,1.00000000000000000E+017)\n");
  EXPECT_EQ(complex(std::numeric_limits<float>::infinity(),
                    std::numeric_limits<float>::quiet_NaN()),
            "                           (Inf,NaN)\n");
}

// A character item has no blank before it only after another one.
TEST(ListOutput, CharacterItems) {
  EXPECT_EQ(record([](ListOutput& list) {
              list.text("ab");
              list.text("c ");
              list.logical(true);
              list.text("d");
              list.text("");
              list.logical(false);
            }),
            " abc  T d F\n");
  EXPECT_EQ(record([](ListOutput& list) { list.text(""); }), " \n");
  EXPECT_EQ(record([](ListOutput&) {}), "\n");
}

TEST(ListOutput, LongRecordsAreNotWrapped) {
  std::string out = record([](ListOutput& list) {
    for (int i = 0; i < 100000; ++i)
      list.integer(i, 4);
  });
  EXPECT_EQ(out.size(), 1200001U);
  EXPECT_EQ(out.find('\n'), 1200000U);
}

TEST(ListOutput, AbandonDropsTheOpenRecordOnly) {
  std::ostringstream out;
  ListOutput list(out);
  list.begin();
  list.logical(true);
  list.end();
  list.begin();
  list.text("lost");
  list.abandon();
  list.flush();
  EXPECT_EQ(out.str(), " T\n");
}

} // namespace f77i
