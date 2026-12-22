#ifndef F77INTERPRET_PARSER_SYMBOL_TABLE_H
#define F77INTERPRET_PARSER_SYMBOL_TABLE_H

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <alias.h>
#include <fun_type.h>

namespace f77i {

struct ASTNode;

struct Symbol {
  bool is_array() const { return dims != nullptr; }

  // Non-owning: the dimension declarators belong to the Decl (or, from slice
  // B on, Dimension) node in the same program unit body, which outlives the
  // table entry. nullptr for a scalar.
  const s::vector<ASTNode*>* dims = nullptr;
  FunType type = FunType(TY::UNKNOWN);
  bool typed = false;
  bool stmt_func = false;  // defined by a statement function statement
};

// Names declared in one program unit plus its IMPLICIT typing rules. Lookup
// is case-insensitive and ignores blanks, since F77 names are both.
struct SymbolTable {
  SymbolTable();

  s::optional<s::reference_wrapper<const Symbol>> find(
      s::string_view name) const
  {
    auto it = mSymbols.find(key(name));
    if (it == mSymbols.end()) return s::nullopt;
    return s::cref(it->second);
  }
  Symbol& declare(s::string_view name) { return mSymbols[key(name)]; }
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

private:
  umap<s::string, Symbol> mSymbols;
  // indexed by letter A..Z; nullopt means no implicit type (IMPLICIT NONE)
  s::array<s::optional<FunType>, 26> mImplicit;
};

} // namespace f77i

#endif // F77INTERPRET_PARSER_SYMBOL_TABLE_H
