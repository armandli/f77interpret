#include <cstring>

#include <sstream>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include <record_writer.h>

namespace f77i {

namespace {

void put(RecordWriter& to, std::string_view text) {
  char* place = to.take(text.size());
  ASSERT_NE(place, nullptr);
  std::memcpy(place, text.data(), text.size());
}

} // namespace

TEST(UnitWriter, AbandonDropsTheOpenRecordOnly) {
  std::ostringstream out;
  OutputStream stream_out(out);
  UnitWriter unit(stream_out);
  unit.open(false);
  put(unit, "one");
  unit.end_statement();
  unit.open(false);
  put(unit, "lost");
  unit.abandon();
  unit.flush();
  EXPECT_EQ(out.str(), "one\n");
}

TEST(UnitWriter, MovesAndBlanks) {
  std::ostringstream out;
  OutputStream stream_out(out);
  UnitWriter unit(stream_out);
  unit.open(false);
  put(unit, "abcdef");
  EXPECT_TRUE(unit.move_to(1));
  put(unit, "X");
  EXPECT_EQ(unit.position(), 2U);
  EXPECT_EQ(unit.length(), 6U);
  EXPECT_TRUE(unit.move_to(8));
  put(unit, "Y");
  EXPECT_TRUE(unit.move_to(0));
  unit.end_statement();
  unit.flush();
  EXPECT_EQ(out.str(), "aXcdef  Y\n");
}

// A record longer than the buffer stays whole until it ends, unless nothing
// can move back in it.
TEST(UnitWriter, LongRecords) {
  std::string part(50000, 'x');
  for (bool stream : {false, true}) {
    std::ostringstream out;
    OutputStream stream_out(out);
    UnitWriter unit(stream_out);
    unit.open(stream);
    for (int i = 0; i < 5; ++i)
      put(unit, part);
    EXPECT_EQ(out.str().empty(), not stream);
    if (not stream) {
      EXPECT_TRUE(unit.move_to(0));
      put(unit, "y");
    }
    unit.end_statement();
    unit.flush();
    EXPECT_EQ(out.str().size(), 250001U);
    EXPECT_EQ(out.str()[0], stream ? 'x' : 'y');
  }
}

TEST(UnitWriter, KeepOpen) {
  std::ostringstream out;
  OutputStream stream_out(out);
  UnitWriter unit(stream_out);
  unit.open(false);
  put(unit, "a");
  unit.keep_open();
  EXPECT_TRUE(unit.next_record());
  put(unit, "b");
  unit.end_statement();
  unit.open(false);
  EXPECT_EQ(unit.position(), 0U);
  put(unit, "c");
  unit.end_statement();
  unit.flush();
  EXPECT_EQ(out.str(), "abc\n");
  // what a move to the left leaves after the position stays, unless the
  // program ends
  for (bool more : {true, false}) {
    out.str("");
    unit.open(false);
    put(unit, "abcdef");
    EXPECT_TRUE(unit.move_to(2));
    unit.keep_open();
    unit.end_statement();
    unit.flush();
    if (more) {
      unit.open(true);
      put(unit, "X");
      unit.end_statement();
    }
    unit.abandon();
    unit.flush();
    EXPECT_EQ(out.str(), more ? "abXdef\n" : "ab");
  }
}

TEST(InternalWriter, RecordsAreBlankFilled) {
  std::string file = "abcdefghijkl";
  InternalWriter out;
  out.open(file.data(), 4, 3);
  put(out, "12");
  EXPECT_TRUE(out.next_record());
  put(out, "3456");
  EXPECT_EQ(out.take(1), nullptr);
  out.end_statement();
  EXPECT_EQ(file, "12  3456ijkl");
  EXPECT_TRUE(out.next_record());
  EXPECT_FALSE(out.next_record());
  EXPECT_EQ(file, "12  3456    ");
}

// a section with gaps between its records, backwards
TEST(InternalWriter, RecordsWithGaps) {
  std::string file = "abcdefghijkl";
  const ArrayDim dims[] = {ArrayDim{1, 2, 2, static_cast<Slot>(-8)}};
  InternalWriter out;
  out.open(file.data() + 8, 4, 2,
           ElementPlaces{reinterpret_cast<std::uintptr_t>(file.data() + 8),
                         dims, 1});
  put(out, "12");
  EXPECT_TRUE(out.next_record());
  put(out, "3456");
  EXPECT_FALSE(out.next_record());
  out.end_statement();
  EXPECT_EQ(file, "3456efgh12  ");
}

TEST(InternalWriter, NoRecord) {
  std::string file = "abcd";
  InternalWriter out;
  out.open(file.data(), 4, 0);
  EXPECT_EQ(out.take(1), nullptr);
  EXPECT_FALSE(out.move_to(2));
  EXPECT_FALSE(out.next_record());
  out.end_statement();
  EXPECT_EQ(file, "abcd");
  EXPECT_TRUE(out.lacks_record(4));
  EXPECT_FALSE(out.lacks_record(5));
}

} // namespace f77i
