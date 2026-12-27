#ifndef F77INTERPRET_PARSER_SYMBOL_TABLE_H
#define F77INTERPRET_PARSER_SYMBOL_TABLE_H

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <alias.h>
#include <fun_type.h>

namespace f77i {

struct ASTNode;
struct Param;

// 40 bytes: the attribute flags are bit-fields in the 8 bytes after type.
struct Symbol {
  bool is_array() const { return dims != nullptr; }
  bool is_param() const { return param != nullptr; }
  bool is_constant_array() const { return is_array() and is_param(); }
  // has a value or storage, so no later statement makes it a procedure
  // (a PARAMETER is separate)
  bool is_variable() const {
    return is_array() or used or value_arg or in_common or saved or
           initialized or equivalenced;
  }
  bool is_procedure() const {
    return external or intrinsic or func_ref or sub_ref or stmt_func;
  }

  // Non-owning: the Bound nodes belong to the Decl or Dimension node in the
  // same program unit body, which outlives the table entry. nullptr for a
  // scalar.
  const s::vector<ASTNode*>* dims = nullptr;
  // Non-owning: the Param node defining a PARAMETER, in the unit body.
  const Param* param = nullptr;
  FunType type = FunType(TY::UNKNOWN);
  bool typed : 1 = false;
  bool stmt_func : 1 = false;  // defined by a statement function statement
  bool external : 1 = false;
  bool intrinsic : 1 = false;  // named in an INTRINSIC statement
  bool dummy : 1 = false;      // dummy argument of the unit
  bool in_common : 1 = false;
  bool saved : 1 = false;      // named in a SAVE statement
  bool initialized : 1 = false;  // in a DATA list or type statement /values/
  bool equivalenced : 1 = false;
  // referenced as a variable or array: a node holds the type the name had
  bool used : 1 = false;
  // so referenced in an executable statement (not a statement function
  // body): a later ENTRY must not make it a dummy
  bool exec_used : 1 = false;
  // the bare argument of an intrinsic in a specification statement or
  // statement function: as used, but may still become an array or PARAMETER
  bool value_arg : 1 = false;
  // its implicit type is part of a PARAMETER (K = KIND(X)): a later type
  // statement must agree and it is no subroutine, but it may still become a
  // variable or a function
  bool inquired : 1 = false;
  // referenced as a function or by CALL (not an intrinsic)
  bool called : 1 = false;
  // referenced as a function, intrinsics included: no longer a variable or
  // subroutine
  bool func_ref : 1 = false;
  // named by a CALL or a SUBROUTINE interface: a subroutine
  bool sub_ref : 1 = false;
  // the generic name of an INTERFACE whose functions differ in type: the type
  // of a reference depends on the arguments
  bool overloaded : 1 = false;
  // passed by name as an actual argument, the name of an intrinsic that
  // cannot be: a later reference to the intrinsic is an error
  bool passed : 1 = false;
  // typed by its use in the length of a FUNCTION header (CHARACTER*(N)
  // FUNCTION F(N)), before the unit's IMPLICIT statements: a type statement
  // may still repeat the type
  bool header : 1 = false;
  // the function of an INTERFACE body with a CHARACTER*(expr) length: typed
  // CHARACTER*(*), but its references have a length
  bool explicit_length : 1 = false;
};

// Names declared in one program unit plus its IMPLICIT typing rules. Lookup
// is case-insensitive and ignores blanks, since F77 names are both.
struct SymbolTable {
  // string_view lookup without building a key (C++20 heterogeneous find),
  // also for other maps keyed by normalized names
  struct KeyHash {
    using is_transparent = void;
    s::size_t operator()(s::string_view k) const {
      return s::hash<s::string_view>{}(k);
    }
  };

  SymbolTable();

  s::optional<s::reference_wrapper<const Symbol>> find(
      s::string_view name) const
  {
    // most F77 sources are upper case: look those up without allocating
    auto it = is_key(name) ? mSymbols.find(name) : mSymbols.find(key(name));
    if (it == mSymbols.end()) return s::nullopt;
    return s::cref(it->second);
  }
  // an existing upper case name is found without building a key
  Symbol& declare(s::string_view name) {
    auto it = is_key(name) ? mSymbols.find(name) : mSymbols.end();
    return it != mSymbols.end() ? it->second : mSymbols[key(name)];
  }
  FunType type_of(s::string_view name) const {
    return type_of(name, find(name));
  }
  // sym is the result of find(name), passed in to avoid a second lookup.
  FunType type_of(
      s::string_view name,
      s::optional<s::reference_wrapper<const Symbol>> sym) const
  {
    if (sym and sym->get().typed) return sym->get().type;
    return implicit_type(name);
  }
  bool is_array(s::string_view name) const {
    auto sym = find(name);
    return sym and sym->get().is_array();
  }
  FunType implicit_type(s::string_view name) const;
  void set_implicit(char first, char last, s::optional<FunType> type);
  s::size_t size() const { return mSymbols.size(); }

  // Normalized name: uppercase, blanks and tabs removed.
  static s::string key(s::string_view name);
  // name is already normalized (no lower case letters, no blanks)
  static bool is_key(s::string_view name);

private:
  s::unordered_map<s::string, Symbol, KeyHash, s::equal_to<>> mSymbols;
  // indexed by letter A..Z; nullopt means no implicit type (IMPLICIT NONE)
  s::array<s::optional<FunType>, 26> mImplicit;
};

} // namespace f77i

#endif // F77INTERPRET_PARSER_SYMBOL_TABLE_H
