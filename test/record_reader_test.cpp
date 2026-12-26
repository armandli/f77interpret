#include <algorithm>
#include <cerrno>
#include <cstring>

#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include <record_reader.h>

namespace f77i {

namespace {

// Bytes in memory, given out at most step at a time as a pipe does.
struct TextStream final : ByteStream {
  TextStream(std::string text, std::size_t step)
    : mText(std::move(text)), mStep(step) {}

  std::int64_t read(char* to, std::size_t size) override {
    if (failing) {
      errno = EIO;
      return -1;
    }
    std::size_t count = std::min({size, mStep, mText.size() - mAt});
    std::memcpy(to, mText.data() + mAt, count);
    mAt += count;
    return static_cast<std::int64_t>(count);
  }
  std::int64_t offset() override { return static_cast<std::int64_t>(mAt); }
  bool seek(std::int64_t offset) override {
    mAt = static_cast<std::size_t>(offset);
    return true;
  }

  bool failing = false;

private:
  std::string mText;
  std::size_t mAt = 0;
  std::size_t mStep;
};

// The next record as a whole; the error if there is none.
std::string next(RecordReader& reader) {
  if (not reader.ready())
    return "error " + std::to_string(static_cast<int>(reader.status().error));
  std::string text(reader.peek(SIZE_MAX));
  reader.take(text.size());
  reader.next_record();
  return text;
}

} // namespace

TEST(UnitReader, Records) {
  for (std::size_t step : {1, 2, 3, 1000}) {
    TextStream in("one\n\ntwo\r\n\r\nlast", step);
    UnitReader reader(in);
    reader.start(0);
    EXPECT_EQ(next(reader), "one");
    EXPECT_EQ(next(reader), "");
    EXPECT_EQ(next(reader), "two");
    EXPECT_EQ(next(reader), "");
    EXPECT_EQ(next(reader), "last");
    EXPECT_FALSE(reader.is_past_end());
    EXPECT_EQ(next(reader), "error -1");
    EXPECT_TRUE(reader.is_past_end());
    EXPECT_EQ(next(reader), "error 5008");
  }
}

// List-directed input sees whole lines, or what is left of the open one.
TEST(UnitReader, Lines) {
  for (std::size_t step : {1, 2, 1000}) {
    TextStream in("one\rtwo\r\n\nlast one\nend", step);
    UnitReader reader(in, 3);
    reader.start(0);
    ASSERT_TRUE(reader.open_line());
    EXPECT_EQ(reader.peek(SIZE_MAX), "one\rtwo\r");
    reader.next_record();
    ASSERT_TRUE(reader.open_line());
    EXPECT_EQ(reader.peek(SIZE_MAX), "");
    reader.next_record();
    ASSERT_TRUE(reader.open_line());
    reader.move_to(5);
    reader.split();
    ASSERT_TRUE(reader.open_line());
    EXPECT_EQ(reader.peek(SIZE_MAX), "one");
    EXPECT_FALSE(reader.ends_file());
    reader.next_record();
    ASSERT_TRUE(reader.open_line());
    EXPECT_EQ(reader.peek(SIZE_MAX), "end");
    EXPECT_TRUE(reader.ends_file());
    reader.move_to(3);
    reader.split();
    EXPECT_FALSE(reader.open_line());
    EXPECT_EQ(reader.status().error, IoError::END_OF_FILE);
    EXPECT_FALSE(reader.open_line());
    EXPECT_EQ(reader.status().error, IoError::AFTER_END);
  }
}

// A line with carriage returns gives a record for each, also if the buffer
// moves in between; the line is searched for its newline only once.
TEST(UnitReader, LinesOfCarriageReturns) {
  constexpr int COUNT = 300000;
  std::string text = "first\n";
  for (int i = 0; i < COUNT; ++i)
    text += std::to_string(i) + "\r";
  text += "last\nnext\n";
  TextStream in(text, 5000);
  UnitReader reader(in);
  reader.start(0);
  EXPECT_EQ(next(reader), "first");
  int same = 0;
  for (int i = 0; i < COUNT and reader.ready(); ++i) {
    same += reader.peek(SIZE_MAX) == std::to_string(i);
    reader.take(9);             // a field that reaches the carriage return
    reader.next_record();
  }
  EXPECT_EQ(same, COUNT);
  EXPECT_EQ(next(reader), "last");
  EXPECT_EQ(next(reader), "next");
  EXPECT_EQ(next(reader), "error -1");
}

// Records around the size of the buffer, and longer ones
TEST(UnitReader, LongRecords) {
  for (std::size_t size : {65534, 65535, 65536, 65537, 300000}) {
    std::string first(size, 'a');
    std::string second(size, 'b');
    TextStream in(first + "\n" + second + "\nc\n", 70000);
    UnitReader reader(in);
    reader.start(0);
    EXPECT_TRUE(next(reader) == first) << size;
    EXPECT_EQ(reader.offset(), static_cast<std::int64_t>(size + 1));
    EXPECT_TRUE(next(reader) == second) << size;
    EXPECT_EQ(next(reader), "c");
    EXPECT_EQ(next(reader), "error -1");
  }
}

TEST(UnitReader, FieldsAndPositions) {
  TextStream in("abcdef\nxyz\n", 1000);
  UnitReader reader(in);
  reader.start(0);
  ASSERT_TRUE(reader.ready());
  reader.move_to(4);
  EXPECT_EQ(reader.peek(5), "ef");
  reader.take(5);               // ends at the end of the record
  EXPECT_EQ(reader.position(), 6U);
  EXPECT_TRUE(reader.hit_end());
  reader.move_to(SIZE_MAX / 2);
  EXPECT_EQ(reader.peek(1), "");
  reader.next_record();
  EXPECT_EQ(next(reader), "xyz");
}

// leave() keeps the start of the record for T, split() does not.
TEST(UnitReader, RecordsThatStayOpen) {
  TextStream in("abcdef\nxyz\n", 1000);
  UnitReader reader(in);
  reader.start(0);
  ASSERT_TRUE(reader.ready());
  reader.take(2);
  reader.leave();
  EXPECT_EQ(reader.offset(), 2);
  ASSERT_TRUE(reader.ready());
  EXPECT_EQ(reader.position(), 2U);
  reader.take(1);
  reader.split();
  EXPECT_EQ(reader.position(), 0U);
  EXPECT_EQ(next(reader), "def");
  // nothing is looked up for a statement that read nothing
  reader.leave();
  EXPECT_EQ(next(reader), "xyz");
  reader.leave();
  EXPECT_FALSE(reader.is_past_end());
  EXPECT_EQ(next(reader), "error -1");
}

TEST(UnitReader, Backspace) {
  TextStream in("one\ntwo\nthree", 1000);
  UnitReader reader(in);
  reader.start(0);
  EXPECT_EQ(next(reader), "one");
  EXPECT_EQ(next(reader), "two");
  EXPECT_TRUE(reader.backspace());
  EXPECT_EQ(next(reader), "two");
  EXPECT_EQ(next(reader), "three");
  EXPECT_TRUE(reader.backspace());
  EXPECT_EQ(next(reader), "three");
  // the record before is not in the buffer
  in.seek(4);
  reader.start(4);
  EXPECT_FALSE(reader.backspace());
}

TEST(UnitReader, ErrorOfTheStream) {
  TextStream in("one\n", 1000);
  UnitReader reader(in);
  reader.start(0);
  in.failing = true;
  EXPECT_EQ(next(reader), "error " + std::to_string(EIO));
}

TEST(InternalReader, ArraysEndAndVariablesDoNot) {
  std::string text = "ab  cd  ";
  InternalReader reader;
  reader.open(text.data(), 4, 2, true);
  EXPECT_EQ(next(reader), "ab  ");
  EXPECT_EQ(next(reader), "cd  ");
  EXPECT_EQ(next(reader), "error -1");
  reader.open(text.data(), 8, 1, false);
  EXPECT_EQ(next(reader), "ab  cd  ");
  EXPECT_EQ(next(reader), "");
  EXPECT_EQ(next(reader), "");
  // an array without elements
  reader.open(nullptr, 4, 0, true);
  EXPECT_EQ(next(reader), "error -1");
}

// a section with gaps between its records, backwards
TEST(InternalReader, RecordsWithGaps) {
  std::string text = "ab  xxxxcd  ";
  const ArrayDim dims[] = {ArrayDim{1, 2, 2, static_cast<Slot>(-8)}};
  InternalReader reader;
  reader.open(text.data() + 8, 4, 2, true, SIZE_MAX,
              ElementPlaces{
                  reinterpret_cast<std::uintptr_t>(text.data() + 8), dims,
                  1});
  EXPECT_EQ(next(reader), "cd  ");
  EXPECT_EQ(next(reader), "ab  ");
  EXPECT_EQ(next(reader), "error -1");
}

} // namespace f77i
