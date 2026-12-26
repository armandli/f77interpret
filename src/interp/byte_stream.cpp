#include <byte_stream.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstring>

#include <algorithm>
#include <iostream>
#include <string>

#include <io_error.h>
#include <signal_queue.h>

namespace f77i {

namespace {

// negative after an error
s::int64_t size_of(int descriptor) {
  struct stat file;
  return ::fstat(descriptor, &file) == 0 ? file.st_size : -1;
}

// A device that has offsets but no size (/dev/null) ends anywhere, although
// the system refuses it.
bool end_at(int descriptor, s::int64_t offset) {
  if (::ftruncate(descriptor, offset) == 0) return true;
  int error = errno;
  struct stat file;
  bool ends = error == EINVAL and ::fstat(descriptor, &file) == 0 and
              S_ISCHR(file.st_mode) and
              (::fcntl(descriptor, F_GETFL) & O_ACCMODE) != O_RDONLY and
              ::lseek(descriptor, 0, SEEK_CUR) >= 0;
  errno = error;
  return ends;
}

} // namespace

IoStatus system_error(s::string_view what) {
  int error = errno != 0 ? errno : EIO;
  return {s::string(what) + ": " + s::strerror(error),
          static_cast<IoError>(error)};
}

s::int64_t ByteStream::read(char*, s::size_t) {
  errno = EBADF;
  return -1;
}

s::size_t ByteStream::write(const char*, s::size_t) {
  errno = EBADF;
  return 0;
}

bool ByteStream::seek_end() {
  errno = ESPIPE;
  return false;
}

bool ByteStream::truncate(s::int64_t) {
  errno = EINVAL;
  return false;
}

s::int64_t FileStream::read(char* to, s::size_t size) {
  if (not mFile) await_input(mDescriptor);
  for (;;) {
    ssize_t count = ::read(mDescriptor, to, size);
    if (count >= 0 or errno != EINTR) return count;
  }
}

s::size_t FileStream::write(const char* from, s::size_t size) {
  s::size_t written = 0;
  while (written != size) {
    // macOS takes no more than INT_MAX bytes at once
    ssize_t count = ::write(mDescriptor, from + written,
                            s::min(size - written, s::size_t{1} << 30));
    if (count < 0 and errno == EINTR) continue;
    if (count < 0) break;
    written += static_cast<s::size_t>(count);
  }
  return written;
}

s::int64_t FileStream::offset() { return ::lseek(mDescriptor, 0, SEEK_CUR); }

bool FileStream::seek(s::int64_t offset) {
  return ::lseek(mDescriptor, offset, SEEK_SET) >= 0;
}

bool FileStream::seek_end() {
  return ::lseek(mDescriptor, 0, SEEK_END) >= 0;
}

bool FileStream::truncate(s::int64_t offset) {
  return end_at(mDescriptor, offset);
}

s::int64_t FileStream::size() const {
  return size_of(mDescriptor);
}

bool FileStream::close() {
  if (mDescriptor < 0) return true;
  int descriptor = s::exchange(mDescriptor, -1);
  return ::close(descriptor) == 0;
}

s::int64_t InputStream::read(char* to, s::size_t size) {
  s::streambuf& buffer = *mIn.rdbuf();
  if (buffer.sgetc() == s::char_traits<char>::eof()) return 0;
  auto ready = s::max<s::streamsize>(buffer.in_avail(), 1);
  return buffer.sgetn(to, s::min(ready, static_cast<s::streamsize>(size)));
}

OutputStream::OutputStream(s::ostream& out, int descriptor)
  : mOut(out),
    mDescriptor(descriptor)
{
  const s::ostream& standard =
      descriptor == STDOUT_FILENO ? s::cout : s::cerr;
  mMoves = out.rdbuf() == standard.rdbuf() and
           ::lseek(descriptor, 0, SEEK_CUR) >= 0;
  struct stat file;
  if (not mMoves or ::fstat(descriptor, &file) != 0 or
      not S_ISREG(file.st_mode))
    return;
  mAppends = (::fcntl(descriptor, F_GETFL) & O_APPEND) != 0;
  mFile = not mAppends;
}

s::int64_t OutputStream::offset() {
  if (not mMoves) return -1;
  mOut.flush();
  return mAppends ? size() : ::lseek(mDescriptor, 0, SEEK_CUR);
}

bool OutputStream::seek(s::int64_t offset) {
  if (not mMoves) {
    errno = ESPIPE;
    return false;
  }
  mOut.flush();
  return ::lseek(mDescriptor, offset, SEEK_SET) >= 0;
}

bool OutputStream::seek_end() {
  s::int64_t end = size();
  return end >= 0 and seek(end);
}

bool OutputStream::truncate(s::int64_t offset) {
  return mMoves and not mAppends ? end_at(mDescriptor, offset)
                                 : ByteStream::truncate(offset);
}

s::int64_t OutputStream::size() const {
  return mMoves ? size_of(mDescriptor) : 0;
}

} // namespace f77i
