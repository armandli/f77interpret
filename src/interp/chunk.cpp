#include <chunk.h>

#include <cassert>

namespace f77i {

namespace {

constexpr OpInfo OP_INFO[] = {
#define F77I_OP(name, operands, pops, pushes) {#name, operands, pops, pushes},
  F77I_OPS
#undef F77I_OP
};

} // namespace

const OpInfo& op_info(Op op) {
  auto index = static_cast<s::size_t>(op);
  assert(index < s::size(OP_INFO));
  return OP_INFO[index];
}

} // namespace f77i
