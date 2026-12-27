#include <ast.h>

namespace f77i {

// Out of line, so that the type_info of ASTNode and of the nodes that casts
// ask for most counts as unique. That of a class whose virtual functions are
// all inline does not on ARM64 macOS (a bit in it says so, see
// _LIBCPP_TYPEINFO_COMPARISON_IMPLEMENTATION), and then dynamic_cast compares
// names, which made compiling about a fifth slower, by an amount that depends
// on where the linker puts them.
ASTNode::~ASTNode() = default;
Var::~Var() = default;
Lit::~Lit() = default;
BinaryOp::~BinaryOp() { delete_children(); }
UnaryOp::~UnaryOp() { delete_children(); }
Call::~Call() { delete_children(); }
Indexing::~Indexing() { delete_children(); }
Substring::~Substring() { delete_children(); }
Triplet::~Triplet() { delete_children(); }
ImpliedDo::~ImpliedDo() { delete_children(); }

} // namespace f77i
