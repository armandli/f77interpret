#include <cstdint>

#include <limits>
#include <string>

#include <gtest/gtest.h>

#include <real_text.h>

// Fields of REAL values; the expected text is gfortran's.

namespace f77i {

namespace {

// a field of an 8-byte value
std::string field(
    FD kind,
    std::int32_t width,
    std::int32_t digits,
    double value,
    std::int32_t scale = 0,
    std::int32_t exponent = -1)
{
  RealText text(value, RealEdit{width, digits, exponent, scale, kind, false,
                                8});
  if (not text.is_valid()) return "invalid";
  std::string out(text.size(), '?');
  text.put(out.data());
  return out;
}

} // namespace

TEST(RealText, RoundsTiesToEven) {
  EXPECT_EQ(field(FD::F, 4, 0, 0.5), "  0.");
  EXPECT_EQ(field(FD::F, 4, 0, 1.5), "  2.");
  EXPECT_EQ(field(FD::F, 4, 0, 2.5), "  2.");
  EXPECT_EQ(field(FD::F, 5, 1, 0.25), "  0.2");
  EXPECT_EQ(field(FD::F, 5, 1, 0.35), "  0.3");
  EXPECT_EQ(field(FD::E, 9, 1, 0.25), "  0.2E+00");
  // digits left of the point are rounded for a negative scale factor
  EXPECT_EQ(field(FD::F, 5, 0, 25.0, -1), "   2.");
  EXPECT_EQ(field(FD::F, 5, 0, 35.0, -1), "   4.");
  EXPECT_EQ(field(FD::F, 5, 0, 996.0, -1), " 100.");
}

TEST(RealText, ExactDigits) {
  EXPECT_EQ(field(FD::F, 0, 60, 0.1),
            ".100000000000000005551115123125782702118158340454101562500000");
  EXPECT_EQ(field(FD::F, 0, 0, 1.0E23), "99999999999999991611392.");
  std::string least = field(FD::F, 0, 1080,
                            std::numeric_limits<double>::denorm_min());
  EXPECT_EQ(least.size(), 1081U);
  EXPECT_EQ(least.substr(320, 8), "00004940");
  EXPECT_EQ(least.substr(1070), "65625000000");
  EXPECT_EQ(field(FD::F, 0, 2, std::numeric_limits<double>::max()).size(),
            312U);
}

TEST(RealText, Exponents) {
  EXPECT_EQ(field(FD::E, 10, 3, 1.0E99), " 0.100+100");
  EXPECT_EQ(field(FD::D, 10, 3, 1.0E98), " 0.100D+99");
  EXPECT_EQ(field(FD::E, 11, 3, 1.0E98, 0, 3), " 0.100E+099");
  EXPECT_EQ(field(FD::E, 9, 3, 1.0E98, 0, 1), "*********");
  EXPECT_EQ(field(FD::E, 0, 3, 1.0E5, 0, 0), "0.100E+6");
  EXPECT_EQ(field(FD::ES, 9, 2, 9.996), " 1.00E+01");
  EXPECT_EQ(field(FD::EN, 11, 2, 999.996), "   1.00E+03");
  EXPECT_EQ(field(FD::EN, 11, 2, 0.0123), "  12.30E-03");
}

TEST(RealText, ScaleFactors) {
  EXPECT_EQ(field(FD::E, 11, 3, 1234.5, 2), "  12.34E+02");
  EXPECT_EQ(field(FD::E, 11, 3, 1234.5, -2), "  0.001E+06");
  EXPECT_EQ(field(FD::E, 11, 3, 1234.5, 4), "  1234.E+00");
  EXPECT_EQ(field(FD::E, 11, 3, 1234.5, 5), "invalid");
  EXPECT_EQ(field(FD::E, 11, 3, 1234.5, -3), "invalid");
  EXPECT_EQ(field(FD::G, 11, 3, 123.0, 5), "   123.    ");
  EXPECT_EQ(field(FD::F, 11, 3, 123.0, 2), "  12300.000");
  EXPECT_EQ(field(FD::ES, 11, 3, 123.0, 2), "  1.230E+02");
}

TEST(RealText, NarrowFields) {
  EXPECT_EQ(field(FD::F, 3, 2, 0.5), ".50");
  EXPECT_EQ(field(FD::F, 4, 2, 0.5), "0.50");
  EXPECT_EQ(field(FD::F, 4, 2, -0.5), "-.50");
  EXPECT_EQ(field(FD::F, 2, 0, -1.0), "**");
  EXPECT_EQ(field(FD::F, 5, 1, -0.0), " -0.0");
  double infinity = std::numeric_limits<double>::infinity();
  EXPECT_EQ(field(FD::F, 2, 0, infinity), "**");
  EXPECT_EQ(field(FD::F, 3, 0, infinity), "Inf");
  EXPECT_EQ(field(FD::F, 3, 0, -infinity), "***");
  EXPECT_EQ(field(FD::F, 8, 0, infinity), "Infinity");
  EXPECT_EQ(field(FD::F, 8, 0, -infinity), "    -Inf");
  EXPECT_EQ(field(FD::E, 5, 0, std::numeric_limits<double>::quiet_NaN()),
            "  NaN");
}

} // namespace f77i
