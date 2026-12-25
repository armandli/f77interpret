#ifndef F77INTERPRET_APP_DESCRIPTOR_INPUT_H
#define F77INTERPRET_APP_DESCRIPTOR_INPUT_H

#include <streambuf>

#include <alias.h>

namespace f77i {

// Input from a file descriptor. Unlike standard libraries' buffers for
// standard input it reads whole blocks, waits for no more than there is, and
// moves when the descriptor is that of a file.
struct DescriptorInput final : s::streambuf {
  explicit DescriptorInput(int descriptor) : mDescriptor(descriptor) {}

protected:
  int_type underflow() override;
  pos_type seekoff(
      off_type offset,
      s::ios::seekdir from,
      s::ios::openmode mode) override;
  pos_type seekpos(pos_type offset, s::ios::openmode mode) override {
    return seekoff(offset, s::ios::beg, mode);
  }

private:
  int mDescriptor;
  char mData[1 << 16];
};

} // namespace f77i

#endif // F77INTERPRET_APP_DESCRIPTOR_INPUT_H
