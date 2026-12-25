#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <format.h>

#include <parser_fixture.h>

// The format specification parser. Expected acceptance and rejection come
// from gfortran -std=legacy -fsyntax-only on FORMAT statements.

namespace f77i {

namespace {

// canonical items of spec, or "error: <message>"
std::string canonical(const std::string& spec, FormatSource source =
                          FormatSource::STATEMENT) {
  auto items = parse_format(spec, source);
  if (not items) return "error: " + items.error();
  return format_items_text(spec, *items);
}

} // namespace

TEST(FormatTest, EditDescriptors) {
  const char* cases[][2] = {
    {"(I5)", "I5"}, {"(I5.3)", "I5.3"}, {"(I0)", "I0"}, {"(I3.5)", "I3.5"},
    {"(F10.2)", "F10.2"}, {"(F0.2)", "F0.2"}, {"(F10)", "F10"},
    {"(E12.4)", "E12.4"}, {"(E12.4E2)", "E12.4E2"}, {"(E12)", "E12"},
    {"(E12.0)", "E12.0"}, {"(E12.4E0)", "E12.4E0"},
    {"(D12.4)", "D12.4"}, {"(D12.4E3)", "D12.4E3"}, {"(D12)", "D12"},
    {"(G12.4)", "G12.4"}, {"(G12.4E2)", "G12.4E2"}, {"(G0)", "G0"},
    {"(G0.5)", "G0.5"}, {"(L2)", "L2"}, {"(L)", "L"}, {"(L0)", "L0"},
    {"(A)", "A"}, {"(A10)", "A10"}, {"(3X)", "3X"}, {"(X)", "1X"},
    {"(T10)", "T10"}, {"(TL5)", "TL5"}, {"(TR5)", "TR5"},
    {"(/)", "/"}, {"(//)", "/,/"}, {"(3/)", "3/"}, {"(I5:)", "I5,:"},
    {"(:)", ":"}, {"(S,SP,SS)", "S,SP,SS"}, {"(BN,BZ)", "BN,BZ"},
    {"(2P)", "2P"}, {"(-2P,F10.2)", "-2P,F10.2"}, {"(+0P)", "0P"},
    // the gfortran -std=legacy extensions
    {"(Z8)", "Z8"}, {"(O8.3)", "O8.3"}, {"(B8)", "B8"}, {"(Z0)", "Z0"},
    {"(EN12.4)", "EN12.4"}, {"(ES12.4E2)", "ES12.4E2"},
    {"(I5,$)", "I5,$"}, {"($)", "$"}, {"('x'$)", "'x',$"},
    // gfortran accepts these meaningless repeat counts
    {"(2T5)", "2T5"}, {"(2S)", "2S"}, {"(2BN)", "2BN"},
  };
  for (const auto& c : cases)
    EXPECT_EQ(canonical(c[0]), c[1]) << c[0];
}

TEST(FormatTest, BlanksAndCaseAreInsignificant) {
  EXPECT_EQ(canonical("( I 5 , F 1 0 . 2 )"), "I5,F10.2");
  EXPECT_EQ(canonical("(i5,f10.2,e12.4e2,a,1x,t5,tl2,tr3,sp,ss,s,bn,bz,2p)"),
            "I5,F10.2,E12.4E2,A,1X,T5,TL2,TR3,SP,SS,S,BN,BZ,2P");
  EXPECT_EQ(canonical("(T L5, B N, S P, - 2 P, F10.2)"),
            "TL5,BN,SP,-2P,F10.2");
  // digits join across blanks, as fixed-form gfortran reads them
  EXPECT_EQ(canonical("(2 2(I5))"), "22(I5)");
  EXPECT_EQ(canonical("(1 0I5)"), "10I5");
  // a form feed is a blank too (gfortran), except in Hollerith text
  EXPECT_EQ(canonical("(1X,\fI3)"), "1X,I3");
  EXPECT_EQ(canonical("(\f1X)"), "1X");
  EXPECT_EQ(canonical("(1X\f)"), "1X");
  std::string holl = "(3Ha\fb)";
  auto items = parse_format(holl, FormatSource::STATEMENT);
  ASSERT_TRUE(items.has_value()) << items.error();
  ASSERT_EQ(items->size(), 1u);
  EXPECT_EQ(holl.substr((*items)[0].offset, (*items)[0].length), "a\fb");
}

TEST(FormatTest, CommasAreOptionalBetweenItems) {
  const char* cases[][2] = {
    {"(I5I3)", "I5,I3"}, {"(I5'x')", "I5,'x'"}, {"('x'I5)", "'x',I5"},
    {"(I5/I3)", "I5,/,I3"}, {"(I5:I3)", "I5,:,I3"}, {"(1XI3)", "1X,I3"},
    {"(I5(I3))", "I5,(I3)"}, {"((I3)I5)", "(I3),I5"},
    {"((I5)(I3))", "(I5),(I3)"}, {"(I5//I3)", "I5,/,/,I3"},
    // F10.2E2 is F10.2 then E2; E12.4D2 is E12.4 then D2
    {"(F10.2E2)", "F10.2,E2"}, {"(E12.4D2)", "E12.4,D2"},
    {"(E12.4EN12)", "E12.4,EN12"}, {"(AB5)", "A,B5"},
    {"(1PE12.4)", "1P,E12.4"}, {"(1P3F10.2)", "1P,3F10.2"},
    {"(1P/F10.2)", "1P,/,F10.2"}, {"(2PF10.2,3PE12.4)", "2P,F10.2,3P,E12.4"},
    {"(1PD12.4,1PG12.4,1PEN12.4)", "1P,D12.4,1P,G12.4,1P,EN12.4"},
    {"(1P)", "1P"}, {"(2P,X)", "2P,1X"}, {"(I5/,I3)", "I5,/,I3"},
    {"(I5,/I3)", "I5,/,I3"}, {"(I5::I3)", "I5,:,:,I3"}, {"($I5)", "$,I5"},
  };
  for (const auto& c : cases)
    EXPECT_EQ(canonical(c[0]), c[1]) << c[0];
}

TEST(FormatTest, RejectedFormats) {
  const char* cases[][2] = {
    {"(I)", "nonnegative width required in the format"},
    {"(I5.)", "digits required after '.' in the format"},
    {"(F)", "nonnegative width required in the format"},
    {"(F10.)", "digits required after '.' in the format"},
    {"(F-1.2)", "nonnegative width required in the format"},
    {"(E)", "nonnegative width required in the format"},
    {"(E12.4E)", "exponent width required after E in the format"},
    {"(G0.5E2)", "G0 takes no exponent width in the format"},
    {"(1P, 3G0.0)", "G0 needs a positive number of digits in the format"},
    {"(Z)", "nonnegative width required in the format"},
    {"(A0)", "zero width for A in the format"},
    {"(0X)", "X needs a positive count in the format"},
    {"(-2X)", "expected P after a signed scale factor in the format"},
    {"(-3I5)", "expected P after a signed scale factor in the format"},
    {"(-P)", "expected a scale factor after '-' in the format"},
    {"(T)", "T needs a positive column in the format"},
    {"(T0)", "T needs a positive column in the format"},
    {"(TL)", "TL needs a positive column in the format"},
    {"(TR0)", "TR needs a positive column in the format"},
    {"(P,F10.2)", "P descriptor requires a scale factor in the format"},
    {"(2PI5)", "comma required after a P descriptor in the format"},
    {"(1P:F10.2)", "comma required after a P descriptor in the format"},
    {"(1P'x')", "comma required after a P descriptor in the format"},
    {"(1PX)", "comma required after a P descriptor in the format"},
    {"(1P(F10.2))", "comma required after a P descriptor in the format"},
    {"(2P,)", "missing item after ',' in the format"},
    {"(0I5)", "zero repeat count in the format"},
    {"(0(I5))", "zero repeat count in the format"},
    {"(3'ab')", "repeat count before a character constant in the format"},
    {"(2:)", "repeat count before ':' in the format"},
    {"(2$)", "repeat count before '$' in the format"},
    {"(I5$)", "'$' must be separated from the preceding edit descriptor by "
              "a comma"},
    {"(I5,)", "missing item after ',' in the format"},
    {"(,I5)", "unexpected ',' in the format"},
    {"(I5,,I3)", "unexpected ',' in the format"},
    {"(I5,/,,I3)", "unexpected ',' in the format"},
    {"(())", "empty group in the format"},
    {"(2())", "empty group in the format"},
    {"(5)", "expected an edit descriptor after 5 in the format"},
    {"(X5)", "expected an edit descriptor after 5 in the format"},
    {"(F10.2.3)", "unexpected '.' in the format"},
    {"(A5.2)", "unexpected '.' in the format"},
    {"(T5.2)", "unexpected '.' in the format"},
    {"(Q)", "unexpected 'Q' in the format"},
    {"(K5)", "unexpected 'K' in the format"},
    {"(I5,\\)", "unexpected '\\' in the format"},
    {"(2 3Habc)", "Hollerith text shorter than its count in the format"},
    {"(0Habc)", "Hollerith count must be positive in the format"},
    {"('abc)", "unterminated character constant in the format"},
    {"(I5", "unexpected end of the format (missing ')')"},
    {"(I5,(I3)", "unexpected end of the format (missing ')')"},
    {"I5", "a format must start with '('"},
    {"", "a format must start with '('"},
  };
  for (const auto& c : cases)
    EXPECT_EQ(canonical(c[0]), std::string("error: ") + c[1]) << c[0];
}

TEST(FormatTest, LaterStandardsAreNotSupported) {
  // gfortran accepts these Fortran 2003/2008 forms; an F77 program has none
  EXPECT_EQ(canonical("(RU,F10.2)"),
            "error: Fortran 2003 edit descriptor 'RU' is not supported");
  EXPECT_EQ(canonical("(DC,F10.2)"),
            "error: Fortran 2003 edit descriptor 'DC' is not supported");
  EXPECT_EQ(canonical("(DT)"),
            "error: Fortran 2003 edit descriptor 'DT' is not supported");
  EXPECT_EQ(canonical("(*(I5))"),
            "error: unlimited format repeat '*' (Fortran 2008) is not "
            "supported");
  EXPECT_EQ(canonical("(DP,F10.2)"),
            "error: Fortran 2003 edit descriptor 'DP' is not supported");
  EXPECT_EQ(canonical("(RP,F10.2)"),
            "error: Fortran 2003 edit descriptor 'RP' is not supported");
}

// gfortran -std=legacy accepts H without a count inconsistently ((H, I3)
// and (I3,H,I2) parse, (1X,H) does not; at run time it is 1H) and widths
// above INT32_MAX, which its run time misreads: both rejected (ADR-032).
TEST(FormatTest, BareHollerithAndHugeNumbersAreRejected) {
  for (const char* spec : {"(H)", "(H, I3)", "(I3,H,I2)", "(H I3)",
                           "(I3,h,)", "(1PH,)"})
    EXPECT_EQ(canonical(spec),
              "error: H edit descriptor without a count is not supported in "
              "the format") << spec;
  for (const char* spec : {"(I2147483648)", "(2147483648I3)",
                           "(I99999999999)", "(F2147483648.2)",
                           "(2147483648X)"})
    EXPECT_EQ(canonical(spec),
              "error: number too large in the format (the limit is "
              "2147483647)") << spec;
  EXPECT_EQ(canonical("(I2147483647)"), "I2147483647");
  EXPECT_EQ(canonical("(2HAB,I3)"), "2HAB,I3");
}

TEST(FormatTest, CharacterAndHollerithText) {
  std::string spec = "(5Hab,cd,I3,'it''s',\"say \"\"x\"\"\",3H(),1H )";
  auto items = parse_format(spec, FormatSource::STATEMENT);
  ASSERT_TRUE(items.has_value()) << items.error();
  ASSERT_EQ(items->size(), 6u);
  auto text = [&](std::size_t i) {
    return spec.substr((*items)[i].offset, (*items)[i].length);
  };
  EXPECT_EQ((*items)[0].kind, FD::HOLLERITH);
  EXPECT_EQ(text(0), "ab,cd");
  EXPECT_EQ((*items)[1].kind, FD::I);
  // quoted text keeps its quotes; a doubled quote stands for one
  EXPECT_EQ((*items)[2].kind, FD::TEXT);
  EXPECT_EQ(text(2), "'it''s'");
  EXPECT_EQ(text(3), "\"say \"\"x\"\"\"");
  // 3H takes the comma after "()" as its third character
  EXPECT_EQ(text(4), "(),");
  // Hollerith text keeps its blanks
  EXPECT_EQ(text(5), " ");
  EXPECT_EQ(canonical("(5habcde)"), "5Habcde");
  EXPECT_EQ(canonical("(2HI5)"), "2HI5");
  EXPECT_EQ(canonical("(05Habcde)"), "5Habcde");
  EXPECT_EQ(canonical("('(x)', I5)"), "'(x)',I5");
  EXPECT_EQ(canonical("('')"), "''");
}

TEST(FormatTest, GroupsAreAFlatPreorderList) {
  std::string spec = "(I5, 2(3(F10.2, 1X), A), L2)";
  auto items = parse_format(spec, FormatSource::STATEMENT);
  ASSERT_TRUE(items.has_value()) << items.error();
  ASSERT_EQ(items->size(), 7u);
  EXPECT_EQ((*items)[1].kind, FD::GROUP);
  EXPECT_EQ((*items)[1].repeat, 2);
  EXPECT_EQ((*items)[1].length, 4u);
  EXPECT_EQ((*items)[2].kind, FD::GROUP);
  EXPECT_EQ((*items)[2].repeat, 3);
  EXPECT_EQ((*items)[2].length, 2u);
  EXPECT_EQ((*items)[3].width, 10);
  EXPECT_EQ((*items)[3].digits, 2);
  EXPECT_EQ((*items)[3].exponent, -1);
  EXPECT_EQ((*items)[6].kind, FD::L);
  EXPECT_EQ(format_items_text(spec, *items), "I5,2(3(F10.2,1X),A),L2");
  EXPECT_EQ(canonical("()"), "");
  EXPECT_EQ(canonical("(5X, 'Results:', /, 3(I5, F10.2))"),
            "5X,'Results:',/,3(I5,F10.2)");
}

TEST(FormatTest, TrailingTextOnlyAfterAConstantFormat) {
  // gfortran ignores text after the ')' of a character-constant format
  EXPECT_EQ(canonical("  (I5) junk", FormatSource::CONSTANT), "I5");
  EXPECT_EQ(canonical("(I5) junk", FormatSource::STATEMENT),
            "error: unexpected text after the format");
  EXPECT_EQ(canonical("(I5)   ", FormatSource::STATEMENT), "I5");
  std::size_t size = 0;
  ASSERT_TRUE(parse_format(" (I5) junk", FormatSource::RUN_TIME, &size));
  EXPECT_EQ(size, 5U);
}

TEST(FormatTest, DeepAndLongFormatsParseFast) {
  auto deep = [](int n) {
    return "(" + std::string(n, '(') + "I5" + std::string(n, ')') + ")";
  };
  auto wide = [](int n) {
    std::string text = "(I5";
    for (int i = 0; i < n; ++i)
      text += ",F10.2";
    return text + ")";
  };
  auto print = [](const std::string& text) {
    auto items = parse_format(text, FormatSource::STATEMENT);
    ASSERT_TRUE(items.has_value());
    format_items_text(text, *items);
  };
  std::string small = deep(25000);
  std::string large = deep(100000);
  parser_test::expect_linear_time([&] { print(small); },
                                  [&] { print(large); }, "nested groups");
  auto items = parse_format(large, FormatSource::STATEMENT);
  ASSERT_TRUE(items.has_value());
  EXPECT_EQ(items->size(), 100001u);
  EXPECT_EQ(items->front().length, 100000u);
  EXPECT_EQ(format_items_text(large, *items).size(), 200002u);
  small = wide(25000);
  large = wide(100000);
  parser_test::expect_linear_time([&] { print(small); },
                                  [&] { print(large); }, "descriptors");
  items = parse_format(large, FormatSource::STATEMENT);
  ASSERT_TRUE(items.has_value());
  EXPECT_EQ(items->size(), 100001u);
}

// libgfortran takes these at run time, gfortran does not when it compiles.
TEST(Format, RunTimeFormatsAreLessStrict) {
  for (const char* spec : {"(I5,)", "(2(I5,),A)", "(I5$)"}) {
    EXPECT_TRUE(canonical(spec, FormatSource::CONSTANT).starts_with("error"))
        << spec;
    EXPECT_FALSE(canonical(spec, FormatSource::RUN_TIME).starts_with("error"))
        << spec;
  }
  EXPECT_EQ(canonical("(I5,)", FormatSource::RUN_TIME), "I5");
  EXPECT_TRUE(canonical("(I5,,A)", FormatSource::RUN_TIME)
                  .starts_with("error"));
}

} // namespace f77i
