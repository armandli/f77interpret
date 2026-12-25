#ifndef F77INTERPRET_INTERP_BYTE_STREAM_H
#define F77INTERPRET_INTERP_BYTE_STREAM_H

#include <cerrno>
#include <cstddef>
#include <cstdint>

#include <istream>
#include <ostream>

#include <alias.h>

namespace f77i {

// The bytes under a unit (ADR-052), without a buffer of their own. A failed
// operation leaves its reason in errno.
struct ByteStream {
  ByteStream() = default;
  ByteStream(const ByteStream&) = delete;
  ByteStream& operator=(const ByteStream&) = delete;
  virtual ~ByteStream() = default;

  // The bytes read, those that are there without waiting for all of size; 0
  // at the end, negative after an error.
  virtual s::int64_t read(char* to, s::size_t size);
  // The bytes written, fewer than size after an error.
  virtual s::size_t write(const char* from, s::size_t size);
  // The offset, from the start; negative if the stream has none (a pipe).
  virtual s::int64_t offset() = 0;
  virtual bool seek(s::int64_t offset) = 0;
  // Moves to the end.
  virtual bool seek_end();
  // Ends the file at offset.
  virtual bool truncate(s::int64_t offset);
  // Whether it is a file on disk, which has a size.
  virtual bool is_file() const { return false; }
  // that size, negative after an error; 0 for others
  virtual s::int64_t size() const { return 0; }
  // Whether the part of a line that a failed write leaves is taken back.
  virtual bool keeps_whole_lines() const { return is_file(); }
  // the system's number of the file, -1 if it has none
  virtual int descriptor() const { return -1; }
  virtual bool close() { return true; }
};

struct FileStream final : ByteStream {
  // takes over the descriptor
  FileStream(int descriptor, bool file) : mDescriptor(descriptor),
                                          mFile(file) {}
  ~FileStream() override { close(); }

  s::int64_t read(char* to, s::size_t size) override;
  s::size_t write(const char* from, s::size_t size) override;
  s::int64_t offset() override;
  bool seek(s::int64_t offset) override;
  bool seek_end() override;
  bool truncate(s::int64_t offset) override;
  bool is_file() const override { return mFile; }
  s::int64_t size() const override;
  int descriptor() const override { return mDescriptor; }
  bool close() override;

private:
  int mDescriptor;              // -1 once closed
  bool mFile;
};

// Standard input: a read waits for one byte only. That of a session has no
// offsets: its lines are not only the program's.
struct InputStream final : ByteStream {
  explicit InputStream(s::istream& in, bool session = false)
    : mIn(in), mSession(session) {}

  s::int64_t read(char* to, s::size_t size) override;
  s::int64_t offset() override {
    if (mSession) return -1;
    return mIn.rdbuf()->pubseekoff(0, s::ios::cur, s::ios::in);
  }
  bool seek(s::int64_t offset) override {
    return mIn.rdbuf()->pubseekoff(offset, s::ios::beg, s::ios::in) >= 0;
  }
  int descriptor() const override { return 0; }

private:
  s::istream& mIn;
  bool mSession;
};

// Standard output and the error stream. Its offsets are those of the
// descriptor, which other programs may share, if out is what goes there and
// the descriptor has offsets (it is redirected to a file).
struct OutputStream final : ByteStream {
  explicit OutputStream(s::ostream& out, int descriptor = -1);

  s::size_t write(const char* from, s::size_t size) override {
    mOut.write(from, static_cast<s::streamsize>(size)).flush();
    if (mOut.good()) return size;
    errno = EIO;
    return 0;
  }
  s::int64_t offset() override;
  bool seek(s::int64_t offset) override;
  bool seek_end() override;
  bool truncate(s::int64_t offset) override;
  // not one that is open for appending: what it had stays
  bool is_file() const override { return mFile; }
  // that would take the offset before every write
  bool keeps_whole_lines() const override { return false; }
  s::int64_t size() const override;
  int descriptor() const override { return mDescriptor; }

private:
  s::ostream& mOut;
  int mDescriptor;
  bool mMoves = false;          // it has offsets
  bool mFile = false;
  bool mAppends = false;        // every write goes to the end of the file
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_BYTE_STREAM_H
