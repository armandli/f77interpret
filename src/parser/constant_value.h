#ifndef F77INTERPRET_PARSER_CONSTANT_VALUE_H
#define F77INTERPRET_PARSER_CONSTANT_VALUE_H

#include <functional>
#include <optional>
#include <string_view>

#include <alias.h>
#include <ast.h>
#include <symbol_table.h>

namespace f77i {

// What the parser knows of the unit that a constant expression is in.
struct ConstantEnv {
  const SymbolTable& symbols;
  // the value of an array bound, 1 for an omitted lower one; nullopt if it is
  // not constant or not known yet
  s::function<s::optional<long long>(const ASTNode*)> bound;
  // that of the variable of an implied DO in DATA; nullopt for other names
  s::function<s::optional<long long>(s::string_view)> loop;
};

// The value of an expression that has arrays in the arguments of intrinsic
// functions, SUM(SHAPE(A)) or SIZE(A(1:3, :)); nullopt if it is no
// constant or an array. The compiler and the VM find it (ADR-062). An error
// in the expression throws compile_error without a line.
s::optional<ConstantValue> constant_value(
    const ASTNode& node,
    const ConstantEnv& env);

} // namespace f77i

#endif // F77INTERPRET_PARSER_CONSTANT_VALUE_H
