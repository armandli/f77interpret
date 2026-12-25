#include <byte_stream.h>

#include <unistd.h>

#include <cstring>

#include <algorithm>
#include <string>

#include <io_error.h>

namespace f77i {

IoStatus system_error(s::string_view what) {
  int error = errno != 0 ? errno : EIO;
  return {s::string(what) + ": " + s::strerror(error),
          static_cast<IoError>(error)};
}

s::int64_t ByteStream::read(char*, s::size_t) {
  errno = EBADF;
  return -1;
}

bool ByteStream::write(const char*, s::size_t) {
  errno = EBADF;
  return false;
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
  for (;;) {
    ssize_t count = ::read(mDescriptor, to, size);
    if (count >= 0 or errno != EINTR) return count;
  }
}

bool FileStream::write(const char* from, s::size_t size) {
  while (size != 0) {
    // macOS takes no more than INT_MAX bytes at once
    ssize_t count = ::write(mDescriptor, from,
                            s::min(size, s::size_t{1} << 30));
    if (count < 0 and errno == EINTR) continue;
    if (count < 0) return false;
    from += count;
    size -= static_cast<s::size_t>(count);
  }
  return true;
}

s::int64_t FileStream::offset() { return ::lseek(mDescriptor, 0, SEEK_CUR); }

bool FileStream::seek(s::int64_t offset) {
  return ::lseek(mDescriptor, offset, SEEK_SET) >= 0;
}

bool FileStream::seek_end() {
  return ::lseek(mDescriptor, 0, SEEK_END) >= 0;
}

bool FileStream::truncate(s::int64_t offset) {
  return ::ftruncate(mDescriptor, offset) == 0;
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

} // namespace f77i
