#include <descriptor_input.h>

#include <unistd.h>

#include <cerrno>

#include <signal_queue.h>

namespace f77i {

DescriptorInput::int_type DescriptorInput::underflow() {
  await_input(mDescriptor);
  ssize_t count;
  do {
    count = ::read(mDescriptor, mData, sizeof mData);
  } while (count < 0 and errno == EINTR);
  if (count <= 0) return traits_type::eof();
  setg(mData, mData, mData + count);
  return traits_type::to_int_type(*gptr());
}

DescriptorInput::pos_type DescriptorInput::seekoff(
    off_type offset,
    s::ios::seekdir from,
    s::ios::openmode)
{
  const pos_type failed(off_type(-1));
  off_t end = ::lseek(mDescriptor, 0, SEEK_CUR);
  if (end < 0) return failed;
  if (from == s::ios::cur) {
    offset += end - (egptr() - gptr());
    if (offset == end - (egptr() - gptr())) return offset;
  } else if (from == s::ios::end) {
    off_t size = ::lseek(mDescriptor, 0, SEEK_END);
    if (size < 0) return failed;
    offset += size;
  }
  setg(mData, mData, mData);
  return ::lseek(mDescriptor, offset, SEEK_SET) < 0 ? failed
                                                    : pos_type(offset);
}

} // namespace f77i
