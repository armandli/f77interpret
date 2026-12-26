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

bool names_storage(Op op) {
  switch (op) {
  case Op::LOAD_I1: case Op::LOAD_I2: case Op::LOAD_I4: case Op::LOAD_R4:
  case Op::LOAD_8: case Op::LOAD_16: case Op::STORE_1: case Op::STORE_2:
  case Op::STORE_4: case Op::STORE_8: case Op::STORE_16: case Op::REF_S:
  case Op::ARG_CELL: case Op::DO_I: case Op::DO_R4: case Op::DO_R8:
  case Op::NEXT_I: case Op::NEXT_I4: case Op::NEXT_R4: case Op::NEXT_R8:
  case Op::NEXT_ELEMENTS: case Op::STEP: case Op::MARK: case Op::FREE_TRIP:
    return true;

  default:
    return false;
  }
}

s::string array_text(const ArrayDesc& array) {
  return array.temporary or array.section ? array.name : "'" + array.name + "'";
}

s::string array_title(const ArrayDesc& array) {
  return (array.temporary or array.section ? "" : "the array ") +
         array_text(array);
}

s::string outside_bounds(
    const ArrayDesc& array,
    s::size_t dim,
    const ArrayDim& d,
    s::int64_t index)
{
  bool open = array.assumed and dim + 1 == array.dims.size();
  return "subscript " + s::to_string(index) + " of dimension " +
         s::to_string(dim + 1) + " of the array " + array_text(array) +
         " is outside its bounds " + s::to_string(d.lower) + ":" +
         (open ? "*" : s::to_string(d.upper));
}

s::string zero_stride(const ArrayDesc& array, s::size_t dim) {
  return "the stride of dimension " + s::to_string(dim + 1) +
         " of a section of the array " + array_text(array) + " is zero";
}

s::string different_lengths(s::uint64_t m, s::uint64_t n) {
  return "different CHARACTER lengths (" + s::to_string(m) + " and " +
         s::to_string(n) + ") in an array constructor; give the length of "
         "all, as in [CHARACTER(5) :: 'A', 'BC']";
}

s::string different_shapes(
    const ArrayDesc& a,
    const ArrayDesc& b,
    s::size_t dim,
    s::uint64_t m,
    s::uint64_t n)
{
  return "the shapes of " + array_text(a) + " and " + array_text(b) +
         " differ: " + s::to_string(m) + " and " + s::to_string(n) +
         " elements in dimension " + s::to_string(dim + 1);
}

Chunk::Extent Chunk::extent() const {
  return Extent{
    .code = code.size(),
    .constants = constants.size(),
    .text = text.size(),
    .arrays = arrays.size(),
    .variables = variables.size(),
    .initials = initials.size(),
    .data = data.size(),
    .names = names.size(),
    .units = units.size(),
    .functions = functions.size(),
    .refs = refs.size(),
    .labels = labels.size(),
    .label_lists = label_lists.size(),
    .formats = formats.size(),
    .format_labels = format_labels.size(),
    .lines = lines.size(),
    .storage_size = storage_size,
    .stack_size = stack_size,
    .format_sites = format_sites,
  };
}

void Chunk::cut(const Extent& to) {
  cut_to(code, to.code);
  cut_to(constants, to.constants);
  text.resize(to.text);
  cut_to(arrays, to.arrays);
  cut_to(variables, to.variables);
  cut_to(initials, to.initials);
  data.resize(to.data);
  cut_to(names, to.names);
  cut_to(units, to.units);
  cut_to(functions, to.functions);
  cut_to(refs, to.refs);
  cut_to(labels, to.labels);
  cut_to(label_lists, to.label_lists);
  cut_to(formats, to.formats);
  cut_to(format_labels, to.format_labels);
  cut_to(lines, to.lines);
  storage_size = to.storage_size;
  stack_size = to.stack_size;
  format_sites = to.format_sites;
}

} // namespace f77i
