#include <symbol_table.h>

#include <cctype>

namespace f77i {

namespace {

s::optional<s::size_t> letter_index(char c) {
  unsigned char u = static_cast<unsigned char>(s::toupper(
      static_cast<unsigned char>(c)));
  if (u < 'A' or u > 'Z') return s::nullopt;
  return static_cast<s::size_t>(u - 'A');
}

} // namespace

SymbolTable::SymbolTable() : mSymbols(), mImplicit() {
  set_implicit('A', 'Z', FunType(TY::REAL));
  set_implicit('I', 'N', FunType(TY::INTEGER));
}

s::string SymbolTable::key(s::string_view name) {
  s::string k;
  k.reserve(name.size());
  for (char c : name) {
    if (c == ' ' or c == '\t') continue;
    k.push_back(static_cast<char>(s::toupper(static_cast<unsigned char>(c))));
  }
  return k;
}

bool SymbolTable::is_key(s::string_view name) {
  for (char c : name)
    if (c == ' ' or c == '\t' or s::islower(static_cast<unsigned char>(c)))
      return false;
  return true;
}

FunType SymbolTable::implicit_type(s::string_view name) const {
  if (name.empty()) return FunType(TY::UNKNOWN);
  s::optional<s::size_t> idx = letter_index(name.front());
  if (not idx or not mImplicit[*idx]) return FunType(TY::UNKNOWN);
  return *mImplicit[*idx];
}

void SymbolTable::set_implicit(
    char first,
    char last,
    s::optional<FunType> type)
{
  s::optional<s::size_t> lo = letter_index(first);
  s::optional<s::size_t> hi = letter_index(last);
  if (not lo or not hi) return;
  for (s::size_t i = *lo; i <= *hi; ++i)
    mImplicit[i] = type;
}

} // namespace f77i
