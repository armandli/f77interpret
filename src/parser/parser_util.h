#ifndef F77INTERPRET_PARSER_PARSER_UTIL_H
#define F77INTERPRET_PARSER_PARSER_UTIL_H

#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <alias.h>
#include <ast.h>
#include <parser.h>
#include <token.h>

namespace f77i {

// Helpers shared by the parser_*.cpp files; include only there.

// F77 has no reserved words: every keyword token can also be a name.
inline bool is_name(TT type) {
  return type == TT::IDENTIFIER or
         (type >= TT::INTEGER and type <= TT::PRECISION);
}

// INTEGER, REAL, DOUBLE PRECISION (any kind), or not known statically.
inline bool real_or_integer(TY type) {
  return type == TY::INTEGER or type == TY::REAL or type == TY::DOUBLE or
         type == TY::UNKNOWN;
}

inline const char* operator_name(BOP op) {
  switch (op) {
  case BOP::ADD:  return "+";
  case BOP::SUB:  return "-";
  case BOP::MUL:  return "*";
  case BOP::DIV:  return "/";
  case BOP::POW:  return "**";
  case BOP::EQ:   return ".EQ.";
  case BOP::NE:   return ".NE.";
  case BOP::LT:   return ".LT.";
  case BOP::LE:   return ".LE.";
  case BOP::GT:   return ".GT.";
  case BOP::GE:   return ".GE.";
  case BOP::AND:  return ".AND.";
  case BOP::OR:   return ".OR.";
  case BOP::EQV:  return ".EQV.";
  case BOP::NEQV: return ".NEQV.";
  case BOP::CAT:  return "//";
  default:        return "?";
  }
}

// Static type of an expression node; UNKNOWN for other nodes.
inline FunType node_type(const ASTNode* node) {
  if (auto* n = dynamic_cast<const Lit*>(node)) return n->type;
  if (auto* n = dynamic_cast<const Var*>(node)) return n->rtype;
  if (auto* n = dynamic_cast<const UnaryOp*>(node)) return n->rtype;
  if (auto* n = dynamic_cast<const BinaryOp*>(node)) return n->rtype;
  if (auto* n = dynamic_cast<const Call*>(node)) return n->rtype;
  if (auto* n = dynamic_cast<const Indexing*>(node)) return n->rtype;
  if (auto* n = dynamic_cast<const Substring*>(node)) return n->rtype;
  if (node != nullptr and node->is_constructor())
    return static_cast<const ArrayConstructor*>(node)->rtype;
  return FunType(TY::UNKNOWN);
}

// A variable, array element or substring: as an actual argument one that the
// procedure may change.
inline bool is_variable_node(const ASTNode* node) {
  if (auto* sub = dynamic_cast<const Substring*>(node)) node = sub->target;
  return dynamic_cast<const Var*>(node) != nullptr or
         dynamic_cast<const Indexing*>(node) != nullptr;
}

// first:last:step, not a subscript
inline bool is_triplet(const ASTNode* index) {
  return index != nullptr and index->is_triplet();
}

inline bool has_triplet(const Indexing& node) {
  return s::ranges::any_of(node.indexes->indexes, is_triplet);
}

// An array section, or a substring of each element of one. Those without a
// Triplet are not found: whether a subscript is an array the compiler knows
// (Compiler::is_section).
inline bool is_section(const ASTNode* node) {
  if (auto* sub = dynamic_cast<const Substring*>(node)) node = sub->target;
  auto* element = dynamic_cast<const Indexing*>(node);
  return element != nullptr and has_triplet(*element);
}

// The reference to an array that the section node is made of.
inline const Indexing& indexing_of(const ASTNode* node) {
  if (auto* sub = dynamic_cast<const Substring*>(node)) node = sub->target;
  return static_cast<const Indexing&>(*node);
}

// nH... rather than a quoted constant
inline bool is_hollerith(const ASTNode* node) {
  auto* lit = dynamic_cast<const Lit*>(node);
  return lit != nullptr and lit->type.type == TY::CHARACTER and
         not lit->value.empty() and
         s::isdigit(static_cast<unsigned char>(lit->value.front()));
}

// A BOZ constant Z'1F', O'17' or B'101' (ADR-041), typed INTEGER.
inline bool is_boz(const ASTNode* node) {
  auto* lit = dynamic_cast<const Lit*>(node);
  return lit != nullptr and lit->type.type == TY::INTEGER and
         not lit->value.empty() and
         s::isalpha(static_cast<unsigned char>(lit->value.front()));
}

// The low 64 bits of a BOZ constant's value; the lexer checked its digits.
inline unsigned long long boz_bits(s::string_view text) {
  int shift = 4;
  char letter = static_cast<char>(s::tolower(text.front()));
  if (letter == 'b') shift = 1;
  else if (letter == 'o') shift = 3;
  unsigned long long bits = 0;
  for (char c : text.substr(text.find_first_of("'\"") + 1)) {
    char lc = static_cast<char>(s::tolower(static_cast<unsigned char>(c)));
    if (s::isdigit(static_cast<unsigned char>(lc)))
      bits = bits << shift | static_cast<unsigned>(lc - '0');
    else if (lc >= 'a' and lc <= 'f')
      bits = bits << shift | static_cast<unsigned>(lc - 'a' + 10);
  }
  return bits;
}

// The first size characters of the Hollerith constant text (nH...) as a
// little-endian value, blank padded: 2HAB is 538985025 as INTEGER
// (gfortran); size is at most 8.
inline unsigned long long hollerith_bits(s::string_view text, s::size_t size) {
  s::string_view chars = text.substr(text.find_first_of("Hh") + 1);
  unsigned long long bits = 0;
  for (s::size_t i = size; i-- > 0;)
    bits = bits << 8 |
           static_cast<unsigned char>(i < chars.size() ? chars[i] : ' ');
  return bits;
}

// The low 8 * size bits of bits as a signed value: INT(Z'FFFF', 2) is -1.
inline long long sign_extended(unsigned long long bits, s::size_t size) {
  s::size_t width = 8 * size;
  if (width < 64) {
    bits &= (1ULL << width) - 1;
    if (bits >> (width - 1) != 0) bits |= ~0ULL << width;
  }
  return static_cast<long long>(bits);
}

// Value of the leading digit run: a length, or the n of an nH constant;
// SIZE_MAX when it does not fit, which every caller rejects as too big.
inline s::size_t leading_number(s::string_view text) {
  s::size_t n = 0;
  for (char c : text) {
    if (not s::isdigit(static_cast<unsigned char>(c))) break;
    if (__builtin_mul_overflow(n, s::size_t{10}, &n) or
        __builtin_add_overflow(n, static_cast<s::size_t>(c - '0'), &n))
      return SIZE_MAX;
  }
  return n;
}

// v is in the range of INTEGER*size (1, 2, 4 or 8 bytes).
inline bool fits_integer_kind(long long v, s::size_t size) {
  if (size >= sizeof(long long)) return true;
  long long max = (1LL << (8 * size - 1)) - 1;
  return v >= -max - 1 and v <= max;
}

// hi - lo + 1, 0 for hi < lo; nullopt past 64 bits.
inline s::optional<long long> extent(long long lo, long long hi) {
  long long n = 0;
  if (hi < lo) return 0;
  if (__builtin_sub_overflow(hi, lo, &n) or __builtin_add_overflow(n, 1, &n))
    return s::nullopt;
  return n;
}

// d truncated toward zero, when it fits INTEGER*size.
inline s::optional<long long> truncated(double d, s::size_t size) {
  double t = s::trunc(d);
  if (not (t >= -0x1p63 and t < 0x1p63)) return s::nullopt;
  auto v = static_cast<long long>(t);
  if (not fits_integer_kind(v, size)) return s::nullopt;
  return v;
}

// d at float precision, as a default REAL value. Beyond the largest float
// plus half an ulp (where round to nearest even would give infinity, and
// the conversion is undefined) it is an infinity, which gfortran
// -std=legacy accepts; HUGE(1.0) = 3.4028235E38 stays finite.
inline double to_float(double d) {
  if (s::isnan(d)) return d;
  if (s::fabs(d) >= 0x1.ffffffp+127) return s::copysign(HUGE_VAL, d);
  return static_cast<double>(static_cast<float>(d));
}

// The value of a real constant's text: blanks and a kind suffix (1.0_8) are
// skipped, D is an exponent letter like E.
inline double real_text(s::string_view text) {
  s::string digits;
  for (char c : text)
    if (c == '_') break;
    else if (c != ' ' and c != '\t' and c != '(' and c != ')')
      digits += c == 'd' or c == 'D' ? 'E' : c;
  return s::strtod(digits.c_str(), nullptr);
}

// Equal F77 names: case-insensitive (ASCII, like F77 names), blanks
// ignored; allocates nothing. Hot in DATA checks, so it walks raw pointers.
inline bool same_name(s::string_view a, s::string_view b) {
  const char* p = a.data();
  const char* q = b.data();
  const char* pe = p + a.size();
  const char* qe = q + b.size();
  while (true) {
    while (p != pe and (*p == ' ' or *p == '\t')) ++p;
    while (q != qe and (*q == ' ' or *q == '\t')) ++q;
    if (p == pe or q == qe) return p == pe and q == qe;
    char c = *p++;
    char d = *q++;
    if (c == d) continue;
    if (c >= 'a' and c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    if (d >= 'a' and d <= 'z') d = static_cast<char>(d - 'a' + 'A');
    if (c != d) return false;
  }
}

// How many leading arguments of intrinsic name may be BOZ constants
// (gfortran -std=legacy, ADR-041): the value of INT, REAL, DBLE, INT2 and
// INT8, both parts of CMPLX, the operands of the bit functions, never a KIND
// argument.
inline s::size_t boz_arguments(s::string_view name) {
  for (s::string_view one : {"INT", "REAL", "DBLE", "INT2", "INT8"})
    if (same_name(name, one)) return 1;
  for (s::string_view two : {"CMPLX", "DCMPLX", "IAND", "IOR", "IEOR", "AND",
                             "OR", "XOR", "BGE", "BGT", "BLE", "BLT",
                             "DSHIFTL", "DSHIFTR"})
    if (same_name(name, two)) return 2;
  return same_name(name, "MERGE_BITS") ? 3 : 0;
}

inline void append(s::vector<ASTNode*>& list, s::unique_ptr<ASTNode> node) {
  list.push_back(node.get());
  node.release();
}

inline s::vector<ASTNode*> release_all(
    s::vector<s::unique_ptr<ASTNode>> nodes)
{
  s::vector<ASTNode*> raw;
  raw.reserve(nodes.size());
  for (s::unique_ptr<ASTNode>& node : nodes)
    raw.push_back(node.release());
  return raw;
}

inline s::vector<ASTNode*> release_all(s::vector<Expr> exprs) {
  s::vector<ASTNode*> raw;
  raw.reserve(exprs.size());
  for (Expr& e : exprs)
    raw.push_back(e.node.release());
  return raw;
}

inline Expr make_unary(UOP op, Expr operand, FunType type) {
  auto node = s::make_unique<UnaryOp>(op, operand.node.get(), type);
  operand.node.release();
  return Expr{s::move(node), type, operand.depth + 1};
}

inline Expr make_var(s::string_view name, FunType type) {
  return Expr{s::make_unique<Var>(name, type), type};
}

inline s::string quoted(s::string_view name) {
  return "'" + s::string(name) + "'";
}

// Folds node, a chain of binary operations, in a loop: a long sum is a
// tree as deep as it is long, too deep to recurse along (ADR-045).
// follow(op) tells whether the chain goes on through op; the operand where
// it ends, the left operand of its innermost operation, is folded by leaf,
// then each operation from the innermost out by step(op, the value of its
// left operand), which folds the right operand itself. A single operation
// allocates nothing.
template <typename Follow, typename Leaf, typename Step>
auto fold_left_chain(
    const ASTNode* node,
    Follow follow,
    Leaf leaf,
    Step step)
{
  auto link = [&](const ASTNode* n) {
    auto* op = dynamic_cast<const BinaryOp*>(n);
    return op != nullptr and follow(*op) ? op : nullptr;
  };
  const BinaryOp* outer = link(node);
  if (outer == nullptr) return leaf(node);
  const BinaryOp* below = link(outer->left);
  if (below == nullptr) return step(*outer, leaf(outer->left));
  s::vector<const BinaryOp*> chain{outer};
  for (; below != nullptr; below = link(below->left))
    chain.push_back(below);
  auto value = leaf(chain.back()->left);
  for (s::size_t i = chain.size(); i-- > 0;)
    value = step(*chain[i], s::move(value));
  return value;
}

// The values that an array constructor lists, those of implied DOs once, and
// what the loops and the length need.
inline s::vector<const ASTNode*> constructor_parts(
    const ArrayConstructor& node)
{
  s::vector<const ASTNode*> parts;
  s::vector<const ASTNode*> open(node.items.rbegin(), node.items.rend());
  if (node.length != nullptr) open.push_back(node.length);
  while (not open.empty()) {
    const ASTNode* item = open.back();
    open.pop_back();
    auto* loop = dynamic_cast<const ImpliedDo*>(item);
    if (loop == nullptr) {
      parts.push_back(item);
      continue;
    }
    open.insert(open.end(), loop->items.rbegin(), loop->items.rend());
    if (loop->step != nullptr) open.push_back(loop->step);
    open.push_back(loop->last);
    open.push_back(loop->first);
  }
  return parts;
}

// The first value that an array constructor lists; nullptr if there is none.
inline const ASTNode* first_item(const ArrayConstructor& node) {
  if (node.items.empty()) return nullptr;
  const ASTNode* item = node.items.front();
  while (auto* loop = dynamic_cast<const ImpliedDo*>(item))
    item = loop->items.front();
  return item;
}

// The operands of an expression node, in source order: walks over a
// long sum, a deep tree, take them from a stack rather than recursing. A
// reference whose value is known has none.
inline s::vector<const ASTNode*> operands(const ASTNode* node) {
  if (auto* b = dynamic_cast<const BinaryOp*>(node))
    return {b->left, b->right};
  if (auto* u = dynamic_cast<const UnaryOp*>(node)) return {u->expr};
  if (auto* c = dynamic_cast<const Call*>(node)) {
    if (c->known != nullptr) return {};
    return {c->arguments.begin(), c->arguments.end()};
  }
  if (auto* i = dynamic_cast<const Indexing*>(node))
    return {i->indexes->indexes.begin(), i->indexes->indexes.end()};
  if (auto* s = dynamic_cast<const Substring*>(node))
    return {s->target, s->first, s->last};
  if (is_triplet(node)) {
    auto* t = static_cast<const Triplet*>(node);
    return {t->first, t->last, t->step};
  }
  if (node != nullptr and node->is_constructor())
    return constructor_parts(*static_cast<const ArrayConstructor*>(node));
  return {};
}

// Whether there is an array constructor in node.
inline bool has_constructor(const ASTNode* node) {
  s::vector<const ASTNode*> open{node};
  while (not open.empty()) {
    const ASTNode* next = open.back();
    open.pop_back();
    if (next != nullptr and next->is_constructor()) return true;
    s::vector<const ASTNode*> parts = operands(next);
    open.insert(open.end(), parts.begin(), parts.end());
  }
  return false;
}

// The variables of the implied DOs in the array constructors in node.
inline s::vector<s::string_view> constructor_loops(const ASTNode* node) {
  s::vector<s::string_view> names;
  s::vector<const ASTNode*> open{node};
  while (not open.empty()) {
    const ASTNode* next = open.back();
    open.pop_back();
    if (next == nullptr) continue;
    if (auto* loop = dynamic_cast<const ImpliedDo*>(next)) {
      names.push_back(static_cast<const Var*>(loop->variable)->name);
      open.insert(open.end(), {loop->first, loop->last, loop->step});
      open.insert(open.end(), loop->items.begin(), loop->items.end());
    } else if (next->is_constructor()) {
      auto& list = static_cast<const ArrayConstructor&>(*next);
      open.push_back(list.length);
      open.insert(open.end(), list.items.begin(), list.items.end());
    } else {
      s::vector<const ASTNode*> parts = operands(next);
      open.insert(open.end(), parts.begin(), parts.end());
    }
  }
  return names;
}

// The first variable in node, with subscripts or without, that test holds
// for; nullptr if there is none. In the items of an array constructor those of
// the implied DOs around them do not count.
template <typename Test>
const Var* find_variable(const ASTNode* node, Test test) {
  struct Loop {
    s::string_view name;
    s::size_t outer;          // index of the one around it; that of none is 0
  };
  s::vector<Loop> loops{Loop{{}, 0}};
  s::vector<s::pair<const ASTNode*, s::size_t>> open{{node, 0}};
  while (not open.empty()) {
    auto [next, around] = open.back();
    open.pop_back();
    if (next == nullptr) continue;
    auto* var = dynamic_cast<const Var*>(next);
    if (auto* element = dynamic_cast<const Indexing*>(next))
      var = element->variable;
    if (var != nullptr) {
      s::size_t i = around;
      while (i != 0 and not same_name(loops[i].name, var->name))
        i = loops[i].outer;
      if (i == 0 and test(*var)) return var;
    }
    s::vector<s::pair<const ASTNode*, s::size_t>> parts;
    if (auto* loop = dynamic_cast<const ImpliedDo*>(next)) {
      for (const ASTNode* limit : {loop->first, loop->last, loop->step})
        parts.emplace_back(limit, around);
      loops.push_back(
          Loop{static_cast<const Var*>(loop->variable)->name, around});
      for (const ASTNode* item : loop->items)
        parts.emplace_back(item, loops.size() - 1);
    } else if (next->is_constructor()) {
      auto& list = static_cast<const ArrayConstructor&>(*next);
      parts.emplace_back(list.length, around);
      for (const ASTNode* item : list.items)
        parts.emplace_back(item, around);
    } else {
      for (const ASTNode* part : operands(next))
        parts.emplace_back(part, around);
    }
    open.insert(open.end(), parts.rbegin(), parts.rend());
  }
  return nullptr;
}

// The uses of the variables of implied DOs in array constructors in node.
inline uset<const ASTNode*> loop_variables(const ASTNode* node) {
  if (constructor_loops(node).empty()) return {};
  uset<const ASTNode*> free;
  find_variable(node, [&free](const Var& var) {
    free.insert(&var);
    return false;
  });
  uset<const ASTNode*> bound;
  s::vector<const ASTNode*> open{node};
  while (not open.empty()) {
    const ASTNode* next = open.back();
    open.pop_back();
    if (dynamic_cast<const Var*>(next) != nullptr and not free.contains(next))
      bound.insert(next);
    s::vector<const ASTNode*> parts = operands(next);
    open.insert(open.end(), parts.begin(), parts.end());
  }
  return bound;
}

// Subscript and substring expressions of a DATA or EQUIVALENCE item; nullptr
// for an omitted one.
inline s::vector<const ASTNode*> subscripts(const ASTNode* item) {
  s::vector<const ASTNode*> exprs;
  if (auto* sub = dynamic_cast<const Substring*>(item)) {
    exprs = subscripts(sub->target);
    exprs.push_back(sub->first);
    exprs.push_back(sub->last);
  } else if (auto* element = dynamic_cast<const Indexing*>(item)) {
    for (const ASTNode* index : element->indexes->indexes) {
      if (not is_triplet(index)) {
        exprs.push_back(index);
        continue;
      }
      s::vector<const ASTNode*> bounds = operands(index);
      exprs.insert(exprs.end(), bounds.begin(), bounds.end());
    }
  }
  return exprs;
}

// kind and assumed length included
inline bool same_type(FunType a, FunType b) {
  return a.type == b.type and a.size == b.size and a.varlen == b.varlen;
}

} // namespace f77i

#endif // F77INTERPRET_PARSER_PARSER_UTIL_H
