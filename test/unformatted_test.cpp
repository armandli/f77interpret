#include <signal.h>
#include <sys/resource.h>

#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstring>

#include <fcntl.h>

#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <interp_fixture.h>
#include <marked_unit.h>
#include <temp_directory.h>

// Unformatted sequential files (ADR-053), beside the program unformatted.
// Expected values are those of gfortran -std=legacy (GCC 16) unless a test
// says otherwise.

namespace f77i {

using interp_test::Result;
using interp_test::run;

namespace {

struct Unformatted : interp_test::FileTest {
  // The four bytes of a record marker.
  static std::string marker(std::int32_t length) {
    std::string bytes(sizeof length, '\0');
    std::memcpy(bytes.data(), &length, sizeof length);
    return bytes;
  }
  static std::string record(const std::string& data) {
    auto size = static_cast<std::int32_t>(data.size());
    return marker(size) + data + marker(size);
  }
  static MarkedUnit unit(const char* name, int flags) {
    int descriptor = ::open(name, flags, 0644);
    return MarkedUnit(std::make_unique<FileStream>(descriptor, true), true,
                      true, IoUnit::NO_RECL, 5);
  }
};

// A file whose write or read number fail (from 1) fails once, a write after
// half of its bytes.
struct FailingStream : ByteStream {
  FailingStream(int descriptor, int write, int read)
    : mFile(descriptor, true), mWrite(write), mRead(read) {}

  std::int64_t read(char* to, std::size_t size) override {
    if (--mRead != 0) return mFile.read(to, size);
    errno = EIO;
    return -1;
  }
  std::size_t write(const char* from, std::size_t size) override {
    if (--mWrite != 0) return mFile.write(from, size);
    std::size_t written = mFile.write(from, size / 2);
    errno = ENOSPC;
    return written;
  }
  std::int64_t offset() override { return mFile.offset(); }
  bool seek(std::int64_t offset) override { return mFile.seek(offset); }
  bool truncate(std::int64_t offset) override {
    return mFile.truncate(offset);
  }
  std::int64_t size() const override { return mFile.size(); }
  bool is_file() const override { return true; }
  bool close() override { return mFile.close(); }

private:
  FileStream mFile;
  int mWrite;
  int mRead;
};

// Runs op on the raw record of a WRITE or READ; the status.
template <typename Op>
IoError transfer(IoUnit& unit, bool input, Op op) {
  Transfer statement;
  statement.formatted = false;
  IoStatus status;
  if (not (input ? unit.begin_read(statement, status)
                 : unit.begin_write(statement, status)))
    return status.error;
  RawRecord& raw = *unit.raw();
  bool ok = op(raw) and (not input or raw.finish_read());
  IoError error = ok ? IoError::NONE : raw.status().error;
  if (input) unit.end_read(error);
  else if (not unit.end_write(not ok) and ok) return unit.take_status().error;
  return error;
}

IoError write_text(IoUnit& unit, const std::string& text) {
  return transfer(unit, false, [&](RawRecord& raw) {
    return raw.write(text.data(), text.size());
  });
}

IoError read_text(IoUnit& unit, std::string& text) {
  return transfer(unit, true, [&](RawRecord& raw) {
    return raw.read(text.data(), text.size());
  });
}

} // namespace

// The bytes are those of gfortran with -fmax-subrecord-length=5.
TEST_F(Unformatted, LongRecordsAreInParts) {
  MarkedUnit out = unit("a", O_RDWR | O_CREAT);
  EXPECT_EQ(write_text(out, "abcdefghijkl"), IoError::NONE);
  EXPECT_EQ(write_text(out, "ABCDE"), IoError::NONE);
  EXPECT_EQ(write_text(out, "0123456789"), IoError::NONE);
  EXPECT_FALSE(out.finish().failed());
  EXPECT_EQ(content("a"),
            marker(-5) + "abcde" + marker(5) + marker(-5) + "fghij" +
            marker(-5) + marker(2) + "kl" + marker(-2) +
            marker(5) + "ABCDE" + marker(5) +
            marker(-5) + "01234" + marker(5) + marker(5) + "56789" +
            marker(-5));
  // BACKSPACE goes over all parts
  EXPECT_FALSE(out.backspace().failed());
  EXPECT_FALSE(out.backspace().failed());
  EXPECT_FALSE(out.backspace().failed());
  std::string text(12, '?');
  EXPECT_EQ(read_text(out, text), IoError::NONE);
  EXPECT_EQ(text, "abcdefghijkl");
  std::string some(2, '?');
  EXPECT_EQ(read_text(out, some), IoError::NONE);
  EXPECT_EQ(some, "AB");
  EXPECT_EQ(read_text(out, text), IoError::SHORT_RECORD);
  EXPECT_EQ(text, "0123456789kl");
  EXPECT_EQ(read_text(out, some), IoError::END_OF_FILE);
}

// What a WRITE replaces is gone, however many parts it had.
TEST_F(Unformatted, PartsAreReplaced) {
  MarkedUnit out = unit("a", O_RDWR | O_CREAT);
  EXPECT_EQ(write_text(out, "abcdefghijkl"), IoError::NONE);
  EXPECT_FALSE(out.backspace().failed());
  EXPECT_EQ(write_text(out, "xy"), IoError::NONE);
  EXPECT_FALSE(out.finish().failed());
  EXPECT_EQ(content("a"), record("xy"));
}

// Markers that cannot be true: the status of three READs and what the first
// one stored. gfortran does not end where a record continues after the end
// of the file, here that is 5017.
TEST_F(Unformatted, WrongMarkers) {
  struct Case {
    std::string bytes;
    const char* out;
  };
  const char* cut = "        5017          -1        5008";
  for (const Case& c : {
           Case{marker(4) + "abcd", "           0          -1        5008"},
           Case{marker(8) + "abcd", "           0          -1        5008"},
           Case{marker(8) + "ab", cut},
           Case{marker(INT32_MAX) + "abcdefgh",
                "           0          -1        5008"},
           Case{marker(INT32_MAX) + "ab", cut},
           Case{marker(-4) + "abcd" + marker(-4),
                "        5017          -1        5008"},
           Case{marker(INT32_MIN) + "abcd", cut},
           Case{marker(-4) + "abcd" + marker(4) + marker(INT32_MIN), cut},
           Case{marker(4) + "abcd" + marker(99) + record("efgh"),
                "           0           0          -1"},
           Case{std::string("ab"), "        5009          -1        5008"}}) {
    create("a", c.bytes);
    Result r = run({"CHARACTER*4 C, D", "OPEN (10, FILE='a',\n"
                    "     1 FORM='UNFORMATTED')", "READ (10, IOSTAT=I) C",
                    "READ (10, IOSTAT=J) D", "READ (10, IOSTAT=K) D",
                    "PRINT *, I, J, K", "END"});
    EXPECT_EQ(r.error, "");
    EXPECT_EQ(r.out, std::string(c.out) + "\n") << c.bytes;
    EXPECT_EQ(content("a"), c.bytes);
  }
}

// BACKSPACE believes no marker that leads out of the file: 22 is EINVAL, and
// the unit stays where it is.
TEST_F(Unformatted, BackspaceOverWrongMarkers) {
  for (std::int32_t wrong : {99, -99, INT32_MAX, INT32_MIN}) {
    create("a", record("abcd") + marker(4) + "efgh" + marker(wrong));
    Result r = run({"CHARACTER*4 C", "OPEN (10, FILE='a',\n"
                    "     1 FORM='UNFORMATTED', POSITION='APPEND')",
                    "BACKSPACE (10, IOSTAT=I)", "READ (10, IOSTAT=J) C",
                    "PRINT *, I, J", "END"});
    EXPECT_EQ(r.error, "");
    EXPECT_EQ(r.out, "          22          -1\n") << wrong;
  }
}

// A WRITE that fails leaves no part of its record; gfortran leaves one
// without its markers.
TEST_F(Unformatted, FailedWriteLeavesNoRecord) {
  Result r = run({"OPEN (10, FILE='a', FORM='UNFORMATTED', RECL=6)",
                  "WRITE (10) 'one'", "WRITE (10, IOSTAT=I) 'long', 'er'",
                  "WRITE (10, IOSTAT=J) 'long', 'est'", "WRITE (10) 'two'",
                  "BACKSPACE 10", "WRITE (10) 'three'",
                  "PRINT *, I, J", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "           0        5016\n");
  EXPECT_EQ(content("a"), record("one") + record("longer") + record("three"));
}

TEST_F(Unformatted, ArraysWithoutElements) {
  Result r = run({"OPEN (10, FILE='a', FORM='UNFORMATTED')",
                  "CALL S(0)", "CALL S(2)", "END",
                  "SUBROUTINE S(N)", "INTEGER A(N)", "DO 10 I = 1, N",
                  "   10 A(I) = I", "WRITE (10) A, (A(I), I = 1, N)",
                  "BACKSPACE 10", "READ (10) A", "PRINT *, A", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(content("a"),
            record("") + record(marker(1) + marker(2) + marker(1) +
                                marker(2)));
  EXPECT_EQ(r.out, "\n           1           2\n");
}

// Large arrays do not go through the buffer.
TEST_F(Unformatted, LargeArrays) {
  Result r = run({"INTEGER A(100000), B(100000)", "DO 10 I = 1, 100000",
                  "   10 A(I) = 7 * I",
                  "OPEN (10, FILE='a', FORM='UNFORMATTED')",
                  "WRITE (10) 1, A, 2", "WRITE (10) 3", "REWIND 10",
                  "READ (10) I, B, J", "READ (10) K", "N = 0",
                  "DO 20 L = 1, 100000",
                  "   20 IF (A(L) .EQ. B(L)) N = N + 1",
                  "PRINT *, I, J, K, N", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "           1           2           3      100000\n");
  EXPECT_EQ(content("a").size(), 400028u);
  EXPECT_EQ(content("a").substr(0, 8), marker(400008) + marker(1));
}

// LOGICAL variables keep bits that are neither .TRUE. nor .FALSE.
TEST_F(Unformatted, LogicalBitsStay) {
  create("a", record(marker(-1)));
  Result r = run({"LOGICAL L, M(2)", "OPEN (10, FILE='a',\n"
                  "     1 FORM='UNFORMATTED')", "READ (10) L",
                  "M(2) = .FALSE.", "BACKSPACE 10", "READ (10) M(1)",
                  "WRITE (10) L, M, M(1)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(content("a"),
            record(marker(-1)) +
            record(marker(-1) + marker(-1) + marker(0) + marker(-1)));
}

// A function that uses the unit while its records are written or read is an
// error, use of another one or INQUIRE is not.
TEST_F(Unformatted, FunctionsInTheList) {
  for (const char* use : {"WRITE (10, IOSTAT=N) I", "READ (10, IOSTAT=N) I",
                          "CLOSE (10, IOSTAT=N)", "REWIND (10, IOSTAT=N)",
                          "BACKSPACE (10, IOSTAT=N)",
                          "ENDFILE (10, IOSTAT=N)"}) {
    Result r = run({"INTEGER A(9999)", "OPEN (10, FILE='a',\n"
                    "     1 FORM='UNFORMATTED')", "WRITE (10) 1, N(2), 3",
                    "REWIND 10", "READ (10) I, A(N(3)), K",
                    "PRINT *, I, A(5021), K", "END",
                    "FUNCTION N(I)", "LOGICAL L", use,
                    "INQUIRE (10, OPENED=L)", "WRITE (11) N, L",
                    "CLOSE (11, STATUS='DELETE')", "END"});
    EXPECT_EQ(r.error, "") << use;
    EXPECT_EQ(r.out, "           1        5021           3\n") << use;
  }
}

// READ from a pipe goes forward, also over what it does not want.
TEST_F(Unformatted, Pipes) {
  int ends[2];
  ASSERT_EQ(::pipe(ends), 0);
  std::string data = record(std::string(9000, 'x')) + record("abcd");
  ASSERT_EQ(::write(ends[1], data.data(), data.size()),
            static_cast<ssize_t>(data.size()));
  ::close(ends[1]);
  MarkedUnit in(std::make_unique<FileStream>(ends[0], false), true, false);
  std::string text(2, '?');
  EXPECT_EQ(read_text(in, text), IoError::NONE);
  EXPECT_EQ(text, "xx");
  text.resize(4);
  EXPECT_EQ(read_text(in, text), IoError::NONE);
  EXPECT_EQ(text, "abcd");
  EXPECT_EQ(read_text(in, text), IoError::END_OF_FILE);
  EXPECT_TRUE(in.rewind().failed());
}

// A pipe gets any number of records that fit in the buffer; a longer one is
// refused before a part of it is sent.
TEST_F(Unformatted, RecordsIntoAPipe) {
  int ends[2];
  ASSERT_EQ(::pipe(ends), 0);
  std::string received;
  std::thread reader([&] {
    char block[4096];
    for (ssize_t n; (n = ::read(ends[0], block, sizeof block)) > 0;)
      received.append(block, static_cast<std::size_t>(n));
    ::close(ends[0]);
  });
  std::string expected;
  {
    MarkedUnit out(std::make_unique<FileStream>(ends[1], false), false, true);
    for (int i = 0; i < 3000; ++i) {
      std::string text(400, static_cast<char>('a' + i % 26));
      EXPECT_EQ(write_text(out, text), IoError::NONE) << i;
      expected += record(text);
    }
    EXPECT_EQ(write_text(out, std::string(65529, 'x')), IoError{ESPIPE});
    std::string longest(65528, 'y');
    EXPECT_EQ(write_text(out, longest), IoError::NONE);
    expected += record(longest);
    EXPECT_FALSE(out.close().failed());
  }
  reader.join();
  EXPECT_EQ(received.size(), expected.size());
  EXPECT_TRUE(received == expected);
}

// A record that the system refuses is not in the file, and those around it
// are; when an earlier one is lost with it, nothing is there after the last
// whole one.
TEST_F(Unformatted, FailingFile) {
  std::string large(80000, 'L');
  for (int write : {1, 2, 3}) {
    int descriptor = ::open("a", O_RDWR | O_CREAT | O_TRUNC, 0644);
    MarkedUnit unit(std::make_unique<FailingStream>(descriptor, write, 0),
                    true, true);
    EXPECT_EQ(write_text(unit, "one"), IoError::NONE);
    EXPECT_EQ(write_text(unit, large), IoError{ENOSPC}) << write;
    EXPECT_EQ(write_text(unit, "two"), IoError::NONE);
    EXPECT_EQ(write_text(unit, "six"), IoError::NONE);
    EXPECT_FALSE(unit.close().failed());
    // the first write is that of the record before
    EXPECT_EQ(content("a"),
              (write == 1 ? "" : record("one")) + record("two") +
              record("six")) << write;
  }
}

// BACKSPACE after a WRITE that failed goes back over nothing else.
TEST_F(Unformatted, BackspaceAfterAFailedWrite) {
  Result r = run({"INTEGER A(9)",
                  "OPEN (10, FILE='a', FORM='UNFORMATTED', RECL=8)",
                  "WRITE (10) 1", "WRITE (10) 2", "WRITE (10, IOSTAT=I) A",
                  "BACKSPACE 10", "WRITE (10) 3",
                  "WRITE (10, IOSTAT=I) A", "BACKSPACE 10", "BACKSPACE 10",
                  "READ (10) K", "PRINT *, I, K", "CLOSE (10)", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "        5016           3\n");
  EXPECT_EQ(content("a").size(), 36);
}

// An error that comes up when the buffer is written later.
TEST_F(Unformatted, LateWriteError) {
  int descriptor = ::open("a", O_RDWR | O_CREAT, 0644);
  MarkedUnit unit(std::make_unique<FailingStream>(descriptor, 2, 0), true,
                  true);
  EXPECT_EQ(write_text(unit, "one"), IoError::NONE);
  unit.flush();
  EXPECT_EQ(write_text(unit, "two"), IoError::NONE);
  EXPECT_EQ(write_text(unit, "six"), IoError::NONE);
  EXPECT_EQ(unit.rewind().error, IoError{ENOSPC});
  EXPECT_EQ(content("a"), record("one"));
  EXPECT_EQ(write_text(unit, "end"), IoError::NONE);
  EXPECT_FALSE(unit.close().failed());
  EXPECT_EQ(content("a"), record("one") + record("end"));
}

// BACKSPACE after a WRITE that reports the late error leaves the records that
// are in the file.
TEST_F(Unformatted, BackspaceAfterALateWriteError) {
  int descriptor = ::open("a", O_RDWR | O_CREAT, 0644);
  MarkedUnit unit(std::make_unique<FailingStream>(descriptor, 2, 0), true,
                  true);
  EXPECT_EQ(write_text(unit, "one"), IoError::NONE);
  unit.flush();
  EXPECT_EQ(write_text(unit, "two"), IoError::NONE);
  unit.flush();
  EXPECT_EQ(write_text(unit, "six"), IoError{ENOSPC});
  EXPECT_FALSE(unit.backspace().failed());
  EXPECT_EQ(write_text(unit, "six"), IoError::NONE);
  EXPECT_FALSE(unit.close().failed());
  EXPECT_EQ(content("a"), record("one") + record("six"));
}

// After an error of the system the next READ takes the same record.
TEST_F(Unformatted, ReadError) {
  std::string large(80000, 'L');
  create("a", record(large) + record("two"));
  MarkedUnit unit(std::make_unique<FailingStream>(::open("a", O_RDONLY), 0,
                                                  2), true, false);
  std::string text(80000, '?');
  EXPECT_EQ(read_text(unit, text), IoError{EIO});
  EXPECT_EQ(read_text(unit, text), IoError::NONE);
  EXPECT_TRUE(text == large);
  text.resize(3);
  EXPECT_EQ(read_text(unit, text), IoError::NONE);
  EXPECT_EQ(text, "two");
}

// 27 is EFBIG. A WRITE only fills the buffer, so a later statement finds the
// error; after it the unit goes on.
TEST_F(Unformatted, WriteErrors) {
  rlimit old;
  ASSERT_EQ(getrlimit(RLIMIT_FSIZE, &old), 0);
  auto handler = std::signal(SIGXFSZ, SIG_IGN);
  rlimit limit = old;
  limit.rlim_cur = 1024;
  ASSERT_EQ(setrlimit(RLIMIT_FSIZE, &limit), 0);
  s::vector<Result> results;
  for (const char* next : {"CLOSE (10, IOSTAT=J)", "REWIND (10, IOSTAT=J)",
                           "ENDFILE (10, IOSTAT=J)",
                           "BACKSPACE (10, IOSTAT=J)",
                           "OPEN (10, FILE='b', IOSTAT=J)",
                           "READ (10, IOSTAT=J)"})
    results.push_back(
        run({"CHARACTER*2000 B", "B = 'x'",
             "OPEN (10, FILE='a', FORM='UNFORMATTED')",
             "WRITE (10, IOSTAT=I) B", next, "PRINT *, I, J", "END"}));
  setrlimit(RLIMIT_FSIZE, &old);
  std::signal(SIGXFSZ, handler);
  for (const Result& r : results) {
    EXPECT_EQ(r.out, "           0          27\n");
    EXPECT_EQ(r.error, "");
  }
}

// ENDFILE connects a unit that was never opened as an unformatted one, at
// the start of its file, which keeps its records until a WRITE; gfortran
// has the second one also after that.
TEST_F(Unformatted, EndfileOfANewUnit) {
  Result r = run({"CHARACTER*3 C", "WRITE (11) 'one'", "WRITE (11) 'two'",
                  "CLOSE (11)", "ENDFILE 11", "ENDFILE (11, IOSTAT=I)",
                  "WRITE (11, '(A)', IOSTAT=J) 'x'", "READ (11) C",
                  "PRINT *, I, J, C", "CLOSE (11)", "ENDFILE 11",
                  "OPEN (11, FORM='FORMATTED', IOSTAT=I)",
                  "WRITE (11) 'new'", "CLOSE (11)", "ENDFILE 12",
                  "READ (12, IOSTAT=J) C", "PRINT *, I, J", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out,
            "        5001        5001 one\n        5002        5008\n");
  EXPECT_EQ(content("fort.11"), record("new"));
}

TEST_F(Unformatted, StandardUnitsAreFormatted) {
  Result r = run({"WRITE (6, IOSTAT=I) 1", "READ (5, IOSTAT=J) K",
                  "PRINT *, I, J", "END"});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.out, "        5001        5001\n");
}

} // namespace f77i
