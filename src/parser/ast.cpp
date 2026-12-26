#include <ast.h>

namespace f77i {

// Out of line, so that the type_info of ASTNode counts as unique. That of a
// class whose virtual functions are all inline does not on ARM64 macOS (a bit
// in it says so, see _LIBCPP_TYPEINFO_COMPARISON_IMPLEMENTATION), and then
// dynamic_cast compares names, which made compiling about a fifth slower.
ASTNode::~ASTNode() = default;

} // namespace f77i
