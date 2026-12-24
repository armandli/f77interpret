#include <parser.h>

#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include <algorithm>
#include <bit>
#include <complex>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <parser_util.h>
#include <typing.h>

namespace f77i {

namespace {

// data_runs and check_data_bounds calls per pass over one DATA list: nested
// implied DOs whose counts depend on outer variables are evaluated trip by
// trip, and past this many steps the checks are left to the interpreter.
constexpr long long DATA_BUDGET = 20000;
// steps every pass gets even when the unit-wide total is spent: enough
// for a DATA list of a few dozen items and simple implied DOs
constexpr long long MIN_DATA_BUDGET = 64;
// calls of the corners-only bounds pass: enough for 16 nested implied DOs
constexpr long long CORNER_BUDGET = 1LL << 16;
// type runs kept per DATA list; a longer alternation is not type checked
constexpr s::size_t MAX_DATA_RUNS = 65536;

// Kind whose range an INTEGER result must fit: its own, default for
// anything else.
s::size_t integer_kind(FunType type) {
  return type.type == TY::INTEGER ? type.size : default_size(TY::INTEGER);
}

// const_int folds only INTEGER operations; UNKNOWN ones may still be
// INTEGER
bool integer_or_unknown(FunType type) {
  return type.type == TY::INTEGER or type.type == TY::UNKNOWN;
}

// The kind a DATA run keeps: INTEGER, REAL and COMPLEX values are range
// checked against it; other types do not split runs by length.
s::size_t numeric_size(FunType type) {
  return type.type == TY::INTEGER or type.type == TY::REAL or
         type.type == TY::COMPLEX ? type.size : 0;
}

// out, computed from x in double precision, as a value of type: rounded to
// REAL*4; a REAL*16 value that under- or overflows a double is unknown.
s::optional<double> rounded(
    double out,
    FunType type,
    s::span<const double> x)
{
  if (type.size == 4) return to_float(out);
  if (type.size == 16 and
      (not s::isfinite(out) or
       (out == 0 and
        s::any_of(x.begin(), x.end(), [](double v) { return v != 0; }))))
    return s::nullopt;
  return out;
}

// gfortran: "Argument of SQRT at (1) has a negative value", "Argument of LOG
// at (1) cannot be less than or equal to zero", "Argument of ASIN at (1)
// must be within the closed interval [-1, 1]", "If the first argument of
// ATAN2 at (1) is zero, then the second argument must not be zero"; nullptr
// for arguments x in the domain of name.
const char* domain_error(s::string_view name, s::span<const double> x) {
  if (name == "SQRT" or name == "DSQRT")
    return x[0] < 0 ? "has a negative value" : nullptr;
  if (name == "LOG" or name == "ALOG" or name == "DLOG" or name == "LOG10" or
      name == "ALOG10" or name == "DLOG10")
    return x[0] <= 0 ? "must be greater than zero" : nullptr;
  if (name == "ASIN" or name == "DASIN" or name == "ACOS" or name == "DACOS")
    return s::fabs(x[0]) > 1 ? "must be between -1 and 1" : nullptr;
  if (x.size() == 2 and
      (name == "ATAN2" or name == "DATAN2" or name == "ATAN"))
    return x[0] == 0 and x[1] == 0 ? "must not both be zero" : nullptr;
  return nullptr;
}

// REAL intrinsics of constant arguments in double precision; nullopt for a
// name not folded or arguments that are not finite.
s::optional<double> fold_real(s::string_view name, s::span<const double> x) {
  using Unary = double (*)(double);
  static const umap<s::string_view, Unary> unary = {
    {"REAL", [](double v) { return v; }}, {"FLOAT", [](double v) { return v; }},
    {"SNGL", [](double v) { return v; }}, {"DBLE", [](double v) { return v; }},
    {"DFLOAT", [](double v) { return v; }},
    {"ABS", [](double v) { return s::fabs(v); }},
    {"DABS", [](double v) { return s::fabs(v); }},
    {"AINT", [](double v) { return s::trunc(v); }},
    {"DINT", [](double v) { return s::trunc(v); }},
    {"ANINT", [](double v) { return s::round(v); }},
    {"DNINT", [](double v) { return s::round(v); }},
    {"SQRT", [](double v) { return s::sqrt(v); }},
    {"DSQRT", [](double v) { return s::sqrt(v); }},
    {"EXP", [](double v) { return s::exp(v); }},
    {"DEXP", [](double v) { return s::exp(v); }},
    {"LOG", [](double v) { return s::log(v); }},
    {"ALOG", [](double v) { return s::log(v); }},
    {"DLOG", [](double v) { return s::log(v); }},
    {"LOG10", [](double v) { return s::log10(v); }},
    {"ALOG10", [](double v) { return s::log10(v); }},
    {"DLOG10", [](double v) { return s::log10(v); }},
    {"SIN", [](double v) { return s::sin(v); }},
    {"DSIN", [](double v) { return s::sin(v); }},
    {"COS", [](double v) { return s::cos(v); }},
    {"DCOS", [](double v) { return s::cos(v); }},
    {"TAN", [](double v) { return s::tan(v); }},
    {"DTAN", [](double v) { return s::tan(v); }},
    {"ASIN", [](double v) { return s::asin(v); }},
    {"DASIN", [](double v) { return s::asin(v); }},
    {"ACOS", [](double v) { return s::acos(v); }},
    {"DACOS", [](double v) { return s::acos(v); }},
    {"ATAN", [](double v) { return s::atan(v); }},
    {"DATAN", [](double v) { return s::atan(v); }},
    {"SINH", [](double v) { return s::sinh(v); }},
    {"DSINH", [](double v) { return s::sinh(v); }},
    {"COSH", [](double v) { return s::cosh(v); }},
    {"DCOSH", [](double v) { return s::cosh(v); }},
    {"TANH", [](double v) { return s::tanh(v); }},
    {"DTANH", [](double v) { return s::tanh(v); }},
  };
  for (double v : x)
    if (not s::isfinite(v)) return s::nullopt;
  if (x.size() == 1) {
    auto it = unary.find(name);
    if (it == unary.end()) return s::nullopt;
    return it->second(x[0]);
  }
  if (name.starts_with("MAX") or name.starts_with("AMAX") or
      name.starts_with("DMAX"))
    return *s::max_element(x.begin(), x.end());
  if (name.starts_with("MIN") or name.starts_with("AMIN") or
      name.starts_with("DMIN"))
    return *s::min_element(x.begin(), x.end());
  if (x.size() != 2) return s::nullopt;
  if (name == "ATAN2" or name == "DATAN2" or name == "ATAN")
    return s::atan2(x[0], x[1]);
  if (name == "MOD" or name == "AMOD" or name == "DMOD")
    return s::fmod(x[0], x[1]);
  if (name == "SIGN" or name == "DSIGN")
    return s::copysign(s::fabs(x[0]), x[1]);
  if (name == "DIM" or name == "DDIM") return s::max(x[0] - x[1], 0.0);
  if (name == "DPROD") return x[0] * x[1];
  return s::nullopt;
}

// HUGE, TINY and EPSILON of a REAL or DOUBLE PRECISION argument.
s::optional<double> model_value(s::string_view name, FunType type) {
  using Float = s::numeric_limits<float>;
  using Double = s::numeric_limits<double>;
  if (type.type != TY::DOUBLE and (type.type != TY::REAL or type.size != 4))
    return s::nullopt;
  bool one = type.type == TY::REAL;
  if (name == "HUGE") return one ? Float::max() : Double::max();
  if (name == "TINY") return one ? Float::min() : Double::min();
  if (name == "EPSILON") return one ? Float::epsilon() : Double::epsilon();
  return s::nullopt;
}

// BIT_SIZE, DIGITS, HUGE, RADIX, RANGE, PRECISION, MAXEXPONENT and
// MINEXPONENT of an argument of type: the parameters of gfortran's number
// models, a COMPLEX one's those of its parts.
s::optional<long long> model_number(s::string_view name, FunType type) {
  struct Model { int digits, range, precision, max, min; };
  s::size_t size = type.size;
  if (type.type == TY::INTEGER) {
    long long bits = static_cast<long long>(8 * size);
    if (name == "BIT_SIZE") return bits;
    if (name == "DIGITS") return bits - 1;
    if (name == "HUGE")
      return static_cast<long long>(~0ULL >> (65 - bits));
    if (name == "RANGE")
      return size == 1 ? 2 : size == 2 ? 4 : size == 4 ? 9 : 18;
  } else if (type.type == TY::REAL or type.type == TY::DOUBLE or
             type.type == TY::COMPLEX) {
    if (type.type == TY::COMPLEX) size /= 2;
    Model m = size == 4 ? Model{24, 37, 6, 128, -125}
            : size == 8 ? Model{53, 307, 15, 1024, -1021}
                        : Model{113, 4931, 33, 16384, -16381};
    if (name == "DIGITS") return m.digits;
    if (name == "RANGE") return m.range;
    if (name == "PRECISION") return m.precision;
    if (name == "MAXEXPONENT") return m.max;
    if (name == "MINEXPONENT") return m.min;
  } else {
    return s::nullopt;
  }
  if (name == "RADIX") return 2;
  return s::nullopt;
}

// The bit functions of constants v: the arguments and result are taken as
// size bytes (size of the first argument for POPCNT, ...); nullopt for
// another name or a shift or position out of range, which gfortran rejects.
s::optional<long long> fold_bits(
    s::string_view name,
    s::span<const long long> v,
    s::size_t size)
{
  int width = static_cast<int>(8 * size);
  unsigned long long mask = ~0ULL >> (64 - width);
  auto a = static_cast<unsigned long long>(v[0]) & mask;
  auto of = [&](unsigned long long bits) { return sign_extended(bits, size); };
  // shifts by the whole width give 0, undefined for a 64-bit operand
  auto left = [&](unsigned long long bits, long long n) {
    return n >= 64 ? 0 : (bits << n) & mask;
  };
  auto right = [&](unsigned long long bits, long long n) {
    return n >= 64 ? 0 : bits >> n;
  };
  if (v.size() == 1) {
    if (name == "NOT") return of(~a);
    if (name == "POPCNT") return s::popcount(a);
    if (name == "POPPAR") return s::popcount(a) % 2;
    if (name == "LEADZ") return s::countl_zero(a) - (64 - width);
    if (name == "TRAILZ") return s::min(s::countr_zero(a), width);
  }
  if (name == "MASKL" or name == "MASKR") {
    if (v[0] < 0 or v[0] > width) return s::nullopt;
    return of(name == "MASKL" ? ~right(mask, v[0]) : ~left(~0ULL, v[0]));
  }
  if (v.size() < 2) return s::nullopt;
  auto b = static_cast<unsigned long long>(v[1]) & mask;
  if (name == "IAND" or name == "AND") return of(a & b);
  if (name == "IOR" or name == "OR") return of(a | b);
  if (name == "IEOR" or name == "XOR") return of(a ^ b);
  long long n = v[1];
  if (v.size() == 3) {
    auto c = static_cast<unsigned long long>(v[2]) & mask;
    if (name == "MERGE_BITS") return of((a & c) | (b & ~c));
    if (name == "IBITS" and n >= 0 and v[2] >= 0 and n <= width - v[2])
      return of(right(a, n) & ~left(~0ULL, v[2]));
  }
  if (name == "ISHFTC") {
    long long field = v.size() == 3 ? v[2] : width;
    if (field <= 0 or field > width or n < -field or n > field)
      return s::nullopt;
    if (n < 0) n += field;
    unsigned long long low = right(mask, width - field);
    unsigned long long bits = a & low;
    return of((a & ~low) |
              ((left(bits, n) | right(bits, field - n)) & low));
  }
  if (v.size() != 2 or n < -width or n > width) return s::nullopt;
  if (name == "ISHFT") return of(n < 0 ? right(a, -n) : left(a, n));
  if (n < 0) return s::nullopt;
  if (name == "SHIFTL" or name == "LSHIFT") return of(left(a, n));
  if (name == "SHIFTR") return of(right(a, n));
  if (name == "SHIFTA" or name == "RSHIFT")
    return of(a) >> s::min(n, 63LL);
  if (n == width) return s::nullopt;
  if (name == "IBSET") return of(a | 1ULL << n);
  if (name == "IBCLR") return of(a & ~(1ULL << n));
  return s::nullopt;
}

// SELECTED_INT_KIND, SELECTED_REAL_KIND (P, R [, RADIX]) of the kinds
// gfortran has; nullopt for another name.
s::optional<long long> selected_kind(
    s::string_view name,
    s::span<const long long> v)
{
  if (name == "SELECTED_INT_KIND") {
    if (v[0] > 38) return -1;
    return v[0] <= 2 ? 1 : v[0] <= 4 ? 2 : v[0] <= 9 ? 4 : v[0] <= 18 ? 8 : 16;
  }
  if (name != "SELECTED_REAL_KIND" or v.size() > 2) return s::nullopt;
  long long r = v.size() == 2 ? v[1] : 0;
  auto kind = [](long long n, long long one, long long two, long long four) {
    return n <= one ? 4 : n <= two ? 8 : n <= four ? 16 : 0;
  };
  int precision = kind(v[0], 6, 15, 33);
  int range = kind(r, 37, 307, 4931);
  if (precision == 0 or range == 0)
    return precision != 0 ? -2 : range != 0 ? -1 : -3;
  return s::max(precision, range);
}

// LEN_TRIM, INDEX, SCAN and VERIFY of constant strings; nullopt for another
// name.
s::optional<long long> fold_search(
    s::string_view name,
    const s::string& text,
    const s::string& set)
{
  s::size_t at = s::string::npos;
  if (name == "INDEX") at = text.find(set);
  else if (name == "SCAN") at = text.find_first_of(set);
  else if (name == "VERIFY") at = text.find_first_not_of(set);
  else if (name == "LEN_TRIM" or name == "LNBLNK")
    at = text.find_last_not_of(' ');
  else return s::nullopt;
  return at == s::string::npos ? 0 : static_cast<long long>(at) + 1;
}

// Appends from to to, merging runs of the same type.
void append_runs(s::vector<DataRun>& to, const s::vector<DataRun>& from) {
  for (const DataRun& run : from) {
    if (not to.empty() and to.back().type == run.type and
        to.back().size == run.size and run.value == nullptr and
        to.back().value == nullptr and
        to.back().hollerith == run.hollerith and
        not __builtin_add_overflow(to.back().count, run.count,
                                   &to.back().count))
      continue;
    to.push_back(run);
  }
}

// gfortran: a Hollerith value initializes any type; otherwise CHARACTER and
// LOGICAL only go with themselves.
bool data_compatible(TY variable, const DataRun& value) {
  if (value.boz) return variable == TY::INTEGER or variable == TY::UNKNOWN;
  if (value.hollerith or variable == TY::UNKNOWN or value.type == TY::UNKNOWN)
    return true;
  if ((variable == TY::CHARACTER) != (value.type == TY::CHARACTER))
    return false;
  return (variable == TY::LOGICAL) == (value.type == TY::LOGICAL);
}

} // namespace

// The first part of node that is not constant: a variable other than a
// PARAMETER or a name in env, a reference to a non-intrinsic function, an
// array element. nullptr when node is a constant expression.
const ASTNode* Parser::non_constant(
    const ASTNode* node,
    const ConstEnv& env) const
{
  if (node == nullptr or dynamic_cast<const Lit*>(node) != nullptr)
    return nullptr;
  if (auto* v = dynamic_cast<const Var*>(node)) {
    for (const auto& [name, value] : env)
      if (same_name(name, v->name)) return nullptr;
    auto sym = mSymbols->find(v->name);
    return sym and sym->get().is_param() ? nullptr : node;
  }
  if (auto* u = dynamic_cast<const UnaryOp*>(node))
    return non_constant(u->expr, env);
  if (dynamic_cast<const BinaryOp*>(node) != nullptr) {
    return fold_left_chain(
        node, [](const BinaryOp&) { return true; },
        [&](const ASTNode* n) { return non_constant(n, env); },
        [&](const BinaryOp& b, const ASTNode* bad) {
          return bad != nullptr ? bad : non_constant(b.right, env);
        });
  }
  if (auto* c = dynamic_cast<const Call*>(node)) {
    if (constant_inquiry(*c)) return nullptr;
    auto intrinsic = any_intrinsic_of(c->name, resolve(c->name));
    if (not intrinsic or not intrinsic->get().constant) return node;
    for (const ASTNode* arg : c->arguments)
      if (const ASTNode* bad = non_constant(arg, env)) return bad;
    return nullptr;
  }
  if (auto* sub = dynamic_cast<const Substring*>(node)) {
    if (const ASTNode* bad = non_constant(sub->target, env)) return bad;
    if (const ASTNode* bad = non_constant(sub->first, env)) return bad;
    return non_constant(sub->last, env);
  }
  return node;
}

s::string Parser::non_constant_reason(const ASTNode* node) const {
  if (auto* v = dynamic_cast<const Var*>(node))
    return quoted(v->name) + " is not a constant";
  if (auto* c = dynamic_cast<const Call*>(node)) {
    if (any_intrinsic_of(c->name, resolve(c->name)))
      return "a reference to the intrinsic " + quoted(c->name) +
             " is not a constant";
    return quoted(c->name) + " is not an intrinsic function";
  }
  if (auto* i = dynamic_cast<const Indexing*>(node))
    return "array element of " + quoted(i->variable->name) +
           " is not a constant";
  return "not a constant expression";
}

// Value of an INTEGER constant expression: literals, INTEGER PARAMETERs,
// names bound in env, + - * / **, and INTEGER intrinsics of constants. The
// value is exact, as in gfortran -std=legacy, which lets 2147483647 + 1
// leave the kind's range: only a conversion (check_const_range) or an
// intrinsic checks it. nullopt for anything else and past 64 bits.
s::optional<long long> Parser::const_int(
    const ASTNode* node,
    const Token& at,
    const ConstEnv& env) const
{
  // Var first: DATA subscripts evaluated trip by trip are mostly implied-DO
  // variables, and a failed dynamic_cast costs a type name comparison
  // a PARAMETER's value was folded once, when it was defined
  if (auto* v = dynamic_cast<const Var*>(node)) {
    // innermost implied DO first; raw pointers keep Debug builds fast
    const auto* bound = env.data();
    for (s::size_t i = env.size(); i-- > 0;)
      if (same_name(bound[i].first, v->name)) return bound[i].second;
    auto sym = mSymbols->find(v->name);
    if (not sym or not sym->get().is_param() or
        sym->get().type.type != TY::INTEGER)
      return s::nullopt;
    return sym->get().param->int_value;
  }
  if (auto* lit = dynamic_cast<const Lit*>(node)) {
    if (lit->type.type != TY::INTEGER) return s::nullopt;
    // INT(Z'FFFFFFFF') is -1: the low 32 bits (gfortran)
    if (is_boz(lit))
      return static_cast<s::int32_t>(
          static_cast<s::uint32_t>(boz_bits(lit->value)));
    return static_cast<long long>(leading_number(lit->value));
  }
  // a REAL, DOUBLE, ... operation is not folded here: without the check
  // INT(REAL(...) + 0.5) nested n deep would fold its argument both here
  // and in const_real at every level, 2**n times
  if (auto* u = dynamic_cast<const UnaryOp*>(node)) {
    if (not integer_or_unknown(u->rtype)) return s::nullopt;
    s::optional<long long> x = const_int(u->expr, at, env);
    if (not x or u->op == UOP::NOT) return s::nullopt;
    if (u->op == UOP::POS) return x;
    if (*x == INT64_MIN) return s::nullopt;
    return -*x;
  }
  if (auto* c = dynamic_cast<const Call*>(node)) {
    if (not integer_or_unknown(c->rtype)) return s::nullopt;
    return fold_intrinsic(*c, at, env);
  }
  auto* b = dynamic_cast<const BinaryOp*>(node);
  if (b == nullptr or not integer_or_unknown(b->rtype)) return s::nullopt;
  return fold_left_chain(
      node, [](const BinaryOp& op) { return integer_or_unknown(op.rtype); },
      [&](const ASTNode* n) { return const_int(n, at, env); },
      [&](const BinaryOp& op, s::optional<long long> l) {
        s::optional<long long> r = const_int(op.right, at, env);
        return int_operation(op, l, r, at);
      });
}

// op applied to the values l and r of its operands, nullopt when either is
// not known.
s::optional<long long> Parser::int_operation(
    const BinaryOp& op,
    s::optional<long long> l,
    s::optional<long long> r,
    const Token& at) const
{
  if (not l or not r) return s::nullopt;
  long long out = 0;
  bool overflowed = false;
  switch (op.op) {
  case BOP::ADD:
    overflowed = __builtin_add_overflow(*l, *r, &out);

  break; case BOP::SUB:
    overflowed = __builtin_sub_overflow(*l, *r, &out);

  break; case BOP::MUL:
    overflowed = __builtin_mul_overflow(*l, *r, &out);

  break; case BOP::DIV:
    if (*r == 0) error(at, "division by zero in a constant expression");
    if (*l == INT64_MIN and *r == -1) return s::nullopt;
    out = *l / *r;

  break; case BOP::POW: {
    if (*l == 0 and *r < 0)
      error(at, "division by zero in a constant expression");
    if (*l == 0 or *l == 1) return *r == 0 ? 1 : *l;
    if (*l == -1) return *r % 2 == 0 ? 1 : -1;
    if (*r < 0) return 0;  // 1 / l**|r| truncates to 0
    // gfortran: "Result of exponentiation exceeds the range of INTEGER(4)"
    // for 2**31 and 3**20, but 2**32 and any other power whose exponent is
    // the kind's bit count or more is 2**31, without an error
    s::size_t kind = integer_kind(op.rtype);
    long long bits = static_cast<long long>(8 * kind);
    if (*r >= bits)
      return bits == 64 ? s::nullopt : s::optional(1LL << (bits - 1));
    out = 1;
    for (long long i = 0; i < *r and not overflowed; ++i)
      overflowed = __builtin_mul_overflow(out, *l, &out);
    if (overflowed or not fits_integer_kind(out, kind)) int_overflow(at, kind);
  }

  break; default:
    return s::nullopt;
  }
  if (overflowed) return s::nullopt;
  return out;
}

// Value of a constant REAL or INTEGER expression of literals, PARAMETERs,
// signs and + - * / (default REAL results rounded to float); nullopt for
// anything else, an error for division by zero.
s::optional<double> Parser::const_real(
    const ASTNode* node,
    const Token& at) const
{
  if (auto* lit = dynamic_cast<const Lit*>(node)) {
    if (lit->type.type == TY::INTEGER)
      return static_cast<double>(*const_int(lit, at));
    if (lit->type.type != TY::REAL and lit->type.type != TY::DOUBLE)
      return s::nullopt;
    double d = real_text(lit->value);
    // a default REAL constant has float precision (2147483647.9 is
    // 2147483648.0); 1.0E-400_16 is no zero
    s::string_view digits = lit->value.substr(0, lit->value.find_first_of(
                                                     "EeDd_"));
    bool zero = digits.find_first_of("123456789") == s::string_view::npos;
    return rounded(d, lit->type, s::array<double, 1>{zero ? 0.0 : 1.0});
  }
  if (auto* u = dynamic_cast<const UnaryOp*>(node)) {
    s::optional<double> x = const_real(u->expr, at);
    if (not x or u->op == UOP::NOT) return s::nullopt;
    return u->op == UOP::NEG ? -*x : *x;
  }
  // a PARAMETER holds its value folded and converted to its own type
  // (INTEGER N = 2.5 is 2, REAL X = 1.0D-50 is 0.0)
  if (auto* v = dynamic_cast<const Var*>(node)) {
    auto sym = mSymbols->find(v->name);
    if (not sym or not sym->get().is_param()) return s::nullopt;
    const Param& param = *sym->get().param;
    if (param.int_value) return static_cast<double>(*param.int_value);
    if (param.type.type == TY::COMPLEX) return s::nullopt;
    return param.real_value;
  }
  // INTEGER intrinsics fold through const_int, REAL ones of constant
  // REAL or INTEGER arguments here (fold_real): conversions, ABS, MOD,
  // SIGN, DIM, MAX, MIN, AINT, ANINT and the elementary functions, computed
  // in double precision and rounded to the result's kind. MPFR, which
  // gfortran uses, may differ in the last bit of an elementary function;
  // a zero (SIN(0.0), LOG(1.0)) is exact either way.
  if (auto* c = dynamic_cast<const Call*>(node)) {
    if (c->rtype.type == TY::INTEGER) {
      s::optional<long long> n = const_int(node, at);
      if (not n) return s::nullopt;
      return static_cast<double>(*n);
    }
    if (c->arguments.empty() or
        (c->rtype.type != TY::REAL and c->rtype.type != TY::DOUBLE))
      return s::nullopt;
    auto intrinsic = any_intrinsic_of(c->name, resolve(c->name));
    if (not intrinsic) return s::nullopt;
    s::string name = SymbolTable::key(c->name);
    // REAL(Z'3F800000') and DBLE(Z'...') take the constant's bits
    if (const ASTNode* arg = c->arguments[0]; is_boz(arg)) {
      unsigned long long bits = boz_bits(static_cast<const Lit*>(arg)->value);
      if (c->arguments.size() != 1) return s::nullopt;
      if (name == "REAL")
        return s::bit_cast<float>(static_cast<s::uint32_t>(bits));
      if (name == "DBLE") return s::bit_cast<double>(bits);
      return s::nullopt;
    }
    if (s::optional<double> value =
            model_value(name, node_type(c->arguments[0])))
      return value;
    // a KIND argument already sized rtype (REAL(1, 8) is DOUBLE
    // PRECISION, REAL(1D39, 4) overflows REAL): fold the arguments before it
    s::size_t kind = intrinsic->get().kind_index;
    s::size_t count = kind != 0 ? s::min(kind, c->arguments.size())
                                : c->arguments.size();
    s::vector<double> x;
    for (s::size_t k = 0; k < count; ++k) {
      const ASTNode* arg = c->arguments[k];
      s::optional<double> v = const_real(arg, at);
      if (not v) return s::nullopt;
      x.push_back(*v);
    }
    if (x.size() == 2 and x[1] == 0 and
        (name == "MOD" or name == "AMOD" or name == "DMOD"))
      error(at, "MOD argument P must not be zero");
    if (const char* why = domain_error(name, x))
      error(at, (x.size() == 1 ? "argument of " : "arguments of ") + name +
            " " + why);
    s::optional<double> out = fold_real(name, x);
    if (not out) return s::nullopt;
    out = rounded(*out, c->rtype, x);
    // gfortran: "Arithmetic overflow converting REAL(8) to REAL(4)" for
    // REAL(1.0D300), SNGL(1.0D300), "Result of EXP overflows its kind"
    if (out and s::isinf(*out)) real_overflow(at, c->rtype);
    return out;
  }
  auto* b = dynamic_cast<const BinaryOp*>(node);
  if (b == nullptr) return s::nullopt;
  if (b->rtype.type == TY::INTEGER) {
    s::optional<long long> n = const_int(node, at);
    if (not n) return s::nullopt;
    return static_cast<double>(*n);
  }
  auto real = [](const BinaryOp& op) {
    return op.rtype.type == TY::REAL or op.rtype.type == TY::DOUBLE;
  };
  if (not real(*b)) return s::nullopt;
  return fold_left_chain(
      node, real, [&](const ASTNode* n) { return const_real(n, at); },
      [&](const BinaryOp& op, s::optional<double> l) {
        s::optional<double> r = const_real(op.right, at);
        return real_operation(op, l, r, at);
      });
}

// op applied to the values l and r of its operands, nullopt when either is
// not known.
s::optional<double> Parser::real_operation(
    const BinaryOp& op,
    s::optional<double> l,
    s::optional<double> r,
    const Token& at) const
{
  if (not l or not r) return s::nullopt;
  double out = 0;
  switch (op.op) {
  case BOP::ADD:
    out = *l + *r;

  break; case BOP::SUB:
    out = *l - *r;

  break; case BOP::MUL:
    out = *l * *r;

  break; case BOP::DIV:
    if (*r == 0) error(at, "division by zero in a constant expression");
    out = *l / *r;

  // gfortran: "Arithmetic overflow" for 0.0**(-1), "Raising a negative REAL
  // at (1) to a REAL power is prohibited"
  break; case BOP::POW:
    if (*l == 0 and *r < 0)
      error(at, "division by zero in a constant expression");
    if (*l < 0 and node_type(op.right).type != TY::INTEGER)
      error(at, "a negative number cannot be raised to a REAL power");
    out = s::pow(*l, *r);

  break; default:
    return s::nullopt;
  }
  return rounded(out, op.rtype, s::array<double, 2>{*l, *r});
}

// Value of a constant expression of any numeric type as a COMPLEX number:
// COMPLEX literals, PARAMETERs, signs, CMPLX, DCMPLX and + - *; nullopt for
// anything else.
s::optional<s::complex<double>> Parser::const_complex(
    const ASTNode* node,
    const Token& at) const
{
  using Value = s::optional<s::complex<double>>;
  FunType type = node_type(node);
  if (type.type != TY::COMPLEX) {
    s::optional<double> x = const_real(node, at);
    return x ? Value(*x) : s::nullopt;
  }
  FunType part = real_of_size(type.size / 2);
  auto value = [&](double re, double im) -> Value {
    s::array<double, 2> x{re, im};
    s::optional<double> r = rounded(re, part, x);
    s::optional<double> i = rounded(im, part, x);
    if (not r or not i) return s::nullopt;
    return s::complex(*r, *i);
  };
  if (auto* lit = dynamic_cast<const Lit*>(node)) {
    s::size_t comma = lit->value.find(',');
    return value(real_text(lit->value.substr(0, comma)),
                 real_text(lit->value.substr(comma + 1)));
  }
  if (auto* u = dynamic_cast<const UnaryOp*>(node)) {
    Value x = const_complex(u->expr, at);
    return x and u->op == UOP::NEG ? Value(-*x) : x;
  }
  if (auto* v = dynamic_cast<const Var*>(node)) {
    auto sym = mSymbols->find(v->name);
    if (not sym or not sym->get().is_param()) return s::nullopt;
    const Param& param = *sym->get().param;
    if (not param.real_value or not param.imag_value) return s::nullopt;
    return s::complex(*param.real_value, *param.imag_value);
  }
  if (auto* c = dynamic_cast<const Call*>(node)) {
    s::string name = SymbolTable::key(c->name);
    if ((name != "CMPLX" and name != "DCMPLX") or c->arguments.empty() or
        is_boz(c->arguments[0]) or
        not intrinsic_of(c->name, resolve(c->name)))
      return s::nullopt;
    Value re = const_complex(c->arguments[0], at);
    // not a KIND argument; CMPLX(0.0, KIND=8) omits the second part
    const ASTNode* second = c->arguments.size() > 1 ? c->arguments[1]
                                                    : nullptr;
    if (not re or (second != nullptr and is_boz(second))) return s::nullopt;
    s::optional<double> im =
        second != nullptr ? const_real(second, at) : re->imag();
    if (not im) return s::nullopt;
    Value out = value(re->real(), *im);
    // gfortran: "Result of CMPLX overflows its kind"
    if (out and ((s::isfinite(re->real()) and s::isinf(out->real())) or
                 (s::isfinite(*im) and s::isinf(out->imag()))))
      real_overflow(at, part);
    return out;
  }
  if (dynamic_cast<const BinaryOp*>(node) == nullptr) return s::nullopt;
  auto folded = [](const BinaryOp& op) {
    return op.rtype.type == TY::COMPLEX and
           (op.op == BOP::ADD or op.op == BOP::SUB or op.op == BOP::MUL);
  };
  if (not folded(*static_cast<const BinaryOp*>(node))) return s::nullopt;
  return fold_left_chain(
      node, folded, [&](const ASTNode* n) { return const_complex(n, at); },
      [&](const BinaryOp& op, Value l) -> Value {
        Value r = const_complex(op.right, at);
        if (not l or not r) return s::nullopt;
        s::complex<double> out = op.op == BOP::ADD ? *l + *r
                               : op.op == BOP::SUB ? *l - *r : *l * *r;
        return value(out.real(), out.imag());
      });
}

// Folds the constant parts of an expression, reporting what gfortran does:
// a quotient of constants with a zero divisor (Y/0.0 is accepted), constant
// powers (0.0**(-1), (-1.0)**0.5) and intrinsic references (MOD(1, 0),
// SQRT(-1.0)). With strict, an operation on the value of an intrinsic
// reference must stay in its kind's range: gfortran folds those later than
// literals and PARAMETERs, with a range check ("Arithmetic overflow" for
// INT(5) + 2147483647, not for 2147483647 + 1), except in a PARAMETER value.
Parser::Folded Parser::check_constants(
    const ASTNode* node,
    const Token& at,
    bool strict) const
{
  Folded out;
  if (node == nullptr) return out;
  if (dynamic_cast<const Lit*>(node) != nullptr or
      dynamic_cast<const Var*>(node) != nullptr) {
    out.constant = non_constant(node) == nullptr;
    if (not out.constant) return out;
    if (node_type(node).type == TY::INTEGER) out.n = const_int(node, at);
    else out.x = const_real(node, at);
    return out;
  }
  if (auto* u = dynamic_cast<const UnaryOp*>(node)) {
    out = check_constants(u->expr, at, strict);
    if (u->op != UOP::NEG) return out;
    if (out.n) out.n = *out.n == INT64_MIN ? s::nullopt : s::optional(-*out.n);
    if (out.x) out.x = -*out.x;
    return out;
  }
  if (dynamic_cast<const BinaryOp*>(node) != nullptr) {
    return fold_left_chain(
        node, [](const BinaryOp&) { return true; },
        [&](const ASTNode* n) { return check_constants(n, at, strict); },
        [&](const BinaryOp& b, Folded l) {
          Folded r = check_constants(b.right, at, strict);
          return check_operation(b, l, r, at, strict);
        });
  }
  if (auto* c = dynamic_cast<const Call*>(node)) {
    auto intrinsic = any_intrinsic_of(c->name, resolve(c->name));
    bool constant = intrinsic and intrinsic->get().constant;
    for (const ASTNode* arg : c->arguments)
      if (arg != nullptr)
        constant = check_constants(arg, at, strict).constant and constant;
    out.constant = constant or constant_inquiry(*c);
    out.called = true;
    if (not out.constant) return out;
    if (c->rtype.type == TY::INTEGER) out.n = const_int(node, at);
    else if (c->rtype.type == TY::COMPLEX) const_complex(node, at);
    else out.x = const_real(node, at);
    return out;
  }
  if (auto* e = dynamic_cast<const Indexing*>(node)) {
    for (const ASTNode* index : e->indexes->indexes)
      check_constants(index, at, strict);
  } else if (auto* sub = dynamic_cast<const Substring*>(node)) {
    bool constant = check_constants(sub->target, at, strict).constant;
    for (const ASTNode* bound : {sub->first, sub->last})
      if (bound != nullptr)
        constant = check_constants(bound, at, strict).constant and constant;
    out.constant = constant;
  }
  return out;
}

// check_constants of an operation whose operands are folded to l and r.
Parser::Folded Parser::check_operation(
    const BinaryOp& op,
    const Folded& l,
    const Folded& r,
    const Token& at,
    bool strict) const
{
  Folded out;
  out.constant = l.constant and r.constant;
  if (not out.constant) return out;
  out.called = l.called or r.called;
  s::optional<double> divisor = r.real();
  auto zero = [&](const ASTNode* node) {
    return node_type(node).type == TY::COMPLEX and
           const_complex(node, at) == s::complex<double>();
  };
  if (op.op == BOP::DIV and
      ((divisor and *divisor == 0) or zero(op.right)))
    error(at, "division by zero in a constant expression");
  // gfortran: "Arithmetic overflow" for (0.0,0.0)**(-1)
  if (op.op == BOP::POW and divisor and *divisor < 0 and zero(op.left))
    error(at, "division by zero in a constant expression");
  strict = strict and out.called;
  if (op.rtype.type == TY::INTEGER) {
    out.n = int_operation(op, l.n, r.n, at);
    if (strict and out.n and not fits_integer_kind(*out.n, op.rtype.size))
      int_overflow(at, op.rtype.size);
  } else if (op.rtype.type == TY::REAL or op.rtype.type == TY::DOUBLE) {
    out.x = real_operation(op, l.real(), r.real(), at);
    if (strict and out.x and s::isinf(*out.x)) real_overflow(at, op.rtype);
  }
  return out;
}

// A constant value converted to target must fit it, as gfortran checks
// assignments, DATA values and PARAMETERs: "Arithmetic overflow converting
// INTEGER(4) to INTEGER(2)", "... REAL(4) to INTEGER(2)", "... REAL(8) to
// REAL(4)", "... COMPLEX(8) to COMPLEX(4)". A value of target's own type is
// not converted: I = 2147483647 + 1 is accepted. Hollerith and BOZ values are
// bit patterns and always fit; a value that does not fold is left to the
// interpreter.
void Parser::check_const_range(
    const ASTNode* value,
    FunType target,
    const Token& at,
    s::string_view what) const
{
  if (is_hollerith(value) or is_boz(value)) return;
  FunType type = node_type(value);
  if (type.type == target.type and type.size == target.size) return;
  s::string range = " exceeds the range of " + type_text(target);
  if (target.type == TY::INTEGER and type.type == TY::INTEGER) {
    s::optional<long long> n = const_int(value, at);
    if (n and not fits_integer_kind(*n, target.size))
      error(at, s::string(what) + " value " + s::to_string(*n) + range);
    return;
  }
  bool cplx = type.type == TY::COMPLEX;
  if (not cplx and type.type != TY::REAL and type.type != TY::DOUBLE) return;
  // the parts, compared as REAL kinds
  s::size_t from = cplx ? type.size / 2 : type.size;
  bool narrow = target.type == TY::REAL and target.size == 4 and from > 4;
  bool parts = target.type == TY::COMPLEX and target.size == 8 and from > 4;
  if (target.type != TY::INTEGER and not narrow and not parts) return;
  s::optional<s::complex<double>> x = const_complex(value, at);
  if (not x) return;
  auto past = [](double part) {
    return s::isfinite(part) and s::isinf(to_float(part));
  };
  if (target.type == TY::INTEGER ? not truncated(x->real(), target.size)
                                 : past(x->real()) or
                                   (parts and past(x->imag())))
    error(at, s::string(what) + " value" + range);
}

// Whether a reference is constant although its arguments need not be: a
// numeric inquiry function, or one whose value inquiry gives.
bool Parser::constant_inquiry(const Call& call) const {
  if (not resolve(call.name).may_be_intrinsic) return false;
  for (s::string_view name : {"BIT_SIZE", "DIGITS", "EPSILON", "HUGE",
                              "MAXEXPONENT", "MINEXPONENT", "PRECISION",
                              "RADIX", "RANGE", "TINY"})
    if (same_name(call.name, name)) return true;
  return inquiry(call).has_value();
}

// The value of an inquiry function's reference that depends only on its
// argument's type and constant array bounds, not on its value (gfortran:
// LEN(C) of a fixed-length C, KIND(X), SIZE(A), UBOUND(A, 1)); nullopt for
// any other reference, an unknown type, length or bound.
s::optional<long long> Parser::inquiry(const Call& call) const {
  if (call.arguments.empty() or not resolve(call.name).may_be_intrinsic)
    return s::nullopt;
  s::string name = SymbolTable::key(call.name);
  const ASTNode* arg = call.arguments[0];
  FunType type = node_type(arg);
  if (name == "LEN") {
    // INTEGER CHAR leaves CHAR(I) UNKNOWN (declared_differs), its length is 1
    if (auto* c = dynamic_cast<const Call*>(arg);
        c != nullptr and type.type == TY::UNKNOWN)
      if (auto in = any_intrinsic_of(c->name, resolve(c->name));
          in and in->get().rule == IR::FIXED)
        type = in->get().fixed;
    if (type.type != TY::CHARACTER or type.varlen) return s::nullopt;
    return static_cast<long long>(type.size);
  }
  if (name == "KIND") {
    if (type.type == TY::UNKNOWN or type.type == TY::VOID) return s::nullopt;
    if (type.type == TY::CHARACTER) return 1;
    return static_cast<long long>(type.type == TY::COMPLEX ? type.size / 2
                                                           : type.size);
  }
  if (s::optional<long long> n = model_number(name, type)) return n;
  bool bytes = name == "SIZEOF" or name == "STORAGE_SIZE";
  if (not bytes and name != "SIZE" and name != "LBOUND" and
      name != "UBOUND" and name != "RANK")
    return s::nullopt;
  auto* v = dynamic_cast<const Var*>(arg);
  if (v == nullptr) return s::nullopt;
  auto sym = mSymbols->find(v->name);
  bool array = sym and sym->get().is_array();
  if (name == "RANK")
    return array ? static_cast<long long>(sym->get().dims->size()) : 0;
  if (bytes) {
    if (type.type == TY::UNKNOWN or type.varlen) return s::nullopt;
    auto size = static_cast<long long>(type.size);
    if (name == "STORAGE_SIZE") return 8 * size;
    s::optional<long long> n = array ? array_size(sym->get(), peek()) : 1;
    if (not n or __builtin_mul_overflow(size, *n, &size)) return s::nullopt;
    return size;
  }
  if (not array) return s::nullopt;
  const ASTNode* dim = call.arguments.size() > 1 ? call.arguments[1] : nullptr;
  if (dim == nullptr)
    return name == "SIZE" ? array_size(sym->get(), peek()) : s::nullopt;
  s::optional<long long> k = const_int(dim, peek());
  const s::vector<ASTNode*>& dims = *sym->get().dims;
  if (not k or *k < 1 or *k > static_cast<long long>(dims.size()))
    return s::nullopt;
  auto* bound = static_cast<const Bound*>(dims[static_cast<s::size_t>(*k - 1)]);
  s::optional<long long> lo =
      bound->lower != nullptr ? const_int(bound->lower, peek()) : 1;
  s::optional<long long> hi = const_int(bound->upper, peek());
  if (not lo or not hi) return s::nullopt;
  // an empty dimension has bounds 1 and 0
  if (*hi < *lo) return name == "LBOUND" ? 1 : 0;
  return name == "LBOUND" ? *lo : name == "UBOUND" ? *hi : *hi - *lo + 1;
}

// INTEGER intrinsics of constant arguments, as gfortran folds them in
// PARAMETER values, lengths and repeat counts: MAX, MIN, MOD, ABS, SIGN,
// DIM (and their INTEGER specific names), the inquiry functions, ICHAR,
// conversions, the bit functions, string searches and kind selections.
s::optional<long long> Parser::fold_intrinsic(
    const Call& call,
    const Token& at,
    const ConstEnv& env) const
{
  s::size_t kind = integer_kind(call.rtype);
  if (s::optional<long long> value = inquiry(call)) {
    // gfortran: "Result of LEN overflows its kind"
    if (not fits_integer_kind(*value, kind)) int_overflow(at, kind);
    return value;
  }
  const s::vector<ASTNode*>& args = call.arguments;
  if (args.empty() or not any_intrinsic_of(call.name, resolve(call.name)))
    return s::nullopt;
  s::string name = SymbolTable::key(call.name);
  FunType first = node_type(args[0]);
  if (first.type == TY::CHARACTER) {
    s::optional<s::string> text = const_chars(args[0]);
    if (not text) return s::nullopt;
    if (name == "LEN") return static_cast<long long>(text->size());
    if (name == "ICHAR" or name == "IACHAR") {
      if (text->size() != 1) return s::nullopt;
      return static_cast<unsigned char>(text->front());
    }
    // BACK is not folded
    if (args.size() > 2 and args[2] != nullptr) return s::nullopt;
    s::optional<s::string> set;
    if (name == "INDEX" or name == "SCAN" or name == "VERIFY") {
      set = const_chars(args[1]);
      if (not set) return s::nullopt;
    }
    return fold_search(name, *text, set.value_or(""));
  }
  bool nearest = name == "NINT" or name == "IDNINT";
  if (nearest or name == "INT" or name == "IFIX" or name == "IDINT" or
      name == "INT2" or name == "INT8" or name == "FLOOR" or
      name == "CEILING") {
    // the result kind, from a KIND argument (call_type): INT(Z'FFFF', 2)
    // takes the low 16 bits, -1; INT(Z'100000001', 8) all 64 (ADR-041)
    if (is_boz(args[0])) {
      return sign_extended(
          boz_bits(static_cast<const Lit*>(args[0])->value), kind);
    }
    // one of the two folds, by the argument's type: trying both would
    // double the work at every nesting level
    if (integer_or_unknown(first)) {
      s::optional<long long> n = const_int(args[0], at, env);
      if (n and not fits_integer_kind(*n, kind)) int_overflow(at, kind);
      return n;
    }
    s::optional<double> r = const_real(args[0], at);
    if (not r) return s::nullopt;
    double x = nearest ? s::round(*r) : name == "FLOOR" ? s::floor(*r)
             : name == "CEILING" ? s::ceil(*r) : *r;
    s::optional<long long> v = truncated(x, kind);
    if (not v) int_overflow(at, kind);
    return v;
  }
  s::vector<long long> values;
  for (const ASTNode* arg : args) {
    s::optional<long long> n;
    if (is_boz(arg))
      n = sign_extended(boz_bits(static_cast<const Lit*>(arg)->value), kind);
    else if (arg != nullptr)
      n = const_int(arg, at, env);
    if (not n) return s::nullopt;
    values.push_back(*n);
  }
  long long a = values[0];
  long long b = values.size() > 1 ? values[1] : 0;
  if (name == "MAX" or name == "MAX0")
    return *s::max_element(values.begin(), values.end());
  if (name == "MIN" or name == "MIN0")
    return *s::min_element(values.begin(), values.end());
  if (name.starts_with("SELECTED")) return selected_kind(name, values);
  // gfortran: "Result of IABS overflows its kind", "Result of DIM
  // overflows its kind"; SIGN is exact like the operators
  auto fitting = [&](long long v) {
    if (not fits_integer_kind(v, kind))
      int_overflow(at, kind);
    return v;
  };
  if (name == "ABS" or name == "IABS" or name == "SIGN" or name == "ISIGN") {
    if (a == INT64_MIN) return s::nullopt;
    a = s::abs(a);
    return values.size() == 1 ? fitting(a) : b >= 0 ? a : -a;
  }
  if (name == "MOD" or name == "MODULO") {
    if (b == 0) error(at, name + " argument P must not be zero");
    if (b == -1) return 0;
    long long rest = a % b;
    return name == "MODULO" and rest != 0 and (rest < 0) != (b < 0) ? rest + b
                                                                    : rest;
  }
  if (name == "DIM" or name == "IDIM") {
    long long diff = 0;
    if (a <= b) return 0;
    if (__builtin_sub_overflow(a, b, &diff)) return s::nullopt;
    return fitting(diff);
  }
  // counts of the argument's bits are default INTEGERs
  bool count = name == "POPCNT" or name == "POPPAR" or name == "LEADZ" or
               name == "TRAILZ";
  s::optional<long long> value =
      fold_bits(name, values, count ? integer_kind(first) : kind);
  // gfortran: "'pos' at (1) must be less than BIT_SIZE('i')", "The absolute
  // value of SHIFT at (1) must be less than or equal to BIT_SIZE('I')";
  // it accepts ISHFTC(1, 5, 4), left to the interpreter
  if (not value)
    for (s::string_view shift : {"IBCLR", "IBITS", "IBSET", "ISHFT", "LSHIFT",
                                 "MASKL", "MASKR", "RSHIFT", "SHIFTA",
                                 "SHIFTL", "SHIFTR"})
      if (name == shift)
        error(at, "bit position or count of " + name + " is out of range");
  return value;
}

// Element count of an array with constant bounds; nullopt otherwise.
s::optional<long long> Parser::array_size(
    const Symbol& sym,
    const Token& at) const
{
  long long n = 1;
  for (const ASTNode* dim : *sym.dims) {
    auto* bound = dynamic_cast<const Bound*>(dim);
    if (bound == nullptr) return s::nullopt;
    s::optional<long long> lo =
        bound->lower ? const_int(bound->lower, at) : 1;
    s::optional<long long> hi = const_int(bound->upper, at);
    if (not lo or not hi) return s::nullopt;
    if (__builtin_mul_overflow(n, s::max(0LL, *hi - *lo + 1), &n))
      return s::nullopt;
  }
  return n;
}

// A DATA item's implied-DO limits and subscripts may only use constants and
// the variables of enclosing implied DOs (active).
void Parser::check_data_item(
    const ASTNode* item,
    const ConstEnv& active,
    const Token& at) const
{
  if (auto* loop = dynamic_cast<const ImpliedDo*>(item)) {
    for (const ASTNode* limit : {loop->first, loop->last, loop->step})
      if (const ASTNode* bad = non_constant(limit, active))
        error(at, "implied DO limit: " + non_constant_reason(bad));
    ConstEnv inner = active;
    inner.emplace_back(dynamic_cast<const Var*>(loop->variable)->name,
                       s::nullopt);
    for (const ASTNode* sub : loop->items)
      check_data_item(sub, inner, at);
    return;
  }
  for (const ASTNode* sub : subscripts(item))
    if (const ASTNode* bad = non_constant(sub, active))
      error(at, "DATA subscript: " + non_constant_reason(bad));
  const ASTNode* base = item;
  if (auto* sub = dynamic_cast<const Substring*>(base)) base = sub->target;
  if (auto* e = dynamic_cast<const Indexing*>(base)) base = e->variable;
  auto* v = dynamic_cast<const Var*>(base);
  auto sym = v ? mSymbols->find(v->name) : s::nullopt;
  // gfortran: "Nonconstant array section in DATA statement"
  if (sym and sym->get().is_array() and not array_size(sym->get(), at))
    error(at, "array " + quoted(v->name) +
          " with non-constant bounds cannot appear in DATA");
}

// gfortran: "Data element above array upper bound".
void Parser::check_data_element(
    const Indexing& element,
    const ConstEnv& env,
    const Token& at) const
{
  auto sym = mSymbols->find(element.variable->name);
  if (not sym or not sym->get().is_array()) return;
  const s::vector<ASTNode*>& dims = *sym->get().dims;
  const s::vector<ASTNode*>& indexes = element.indexes->indexes;
  if (dims.size() != indexes.size()) return;
  for (s::size_t i = 0; i < dims.size(); ++i) {
    auto* bound = dynamic_cast<const Bound*>(dims[i]);
    s::optional<long long> sub = const_int(indexes[i], at, env);
    if (bound == nullptr or not sub) continue;
    s::optional<long long> lo =
        bound->lower ? const_int(bound->lower, at) : 1;
    if (lo and *sub < *lo)
      error(at, "DATA element of " + quoted(element.variable->name) +
            " below the array lower bound");
    if (dynamic_cast<const Star*>(bound->upper) != nullptr) continue;
    s::optional<long long> hi = const_int(bound->upper, at);
    if (hi and *sub > *hi)
      error(at, "DATA element of " + quoted(element.variable->name) +
            " above the array upper bound");
  }
}

// Checks the elements a DATA item names against constant array bounds. With
// corners, each implied DO visits only its first and last trip; otherwise
// it visits those and then its interior trips while the budget lasts.
void Parser::check_data_bounds(
    const ASTNode* item,
    const ConstEnv& env,
    const Token& at,
    bool corners)
{
  if (--mDataBudget < 0) return;
  if (auto* e = dynamic_cast<const Indexing*>(item)) {
    check_data_element(*e, env, at);
    return;
  }
  if (auto* sub = dynamic_cast<const Substring*>(item)) {
    if (auto* e = dynamic_cast<const Indexing*>(sub->target))
      check_data_element(*e, env, at);
    return;
  }
  auto* loop = dynamic_cast<const ImpliedDo*>(item);
  if (loop == nullptr) return;
  s::optional<long long> first = const_int(loop->first, at, env);
  s::optional<long long> last = const_int(loop->last, at, env);
  s::optional<long long> step = loop->step ? const_int(loop->step, at, env)
                                           : 1;
  if (not first or not last or not step) return;
  if (*step == 0) error(at, "implied DO step must not be zero");
  long long span = 0;
  if (__builtin_sub_overflow(*last, *first, &span)) return;
  long long trips = span / *step + 1;
  if (trips <= 0) return;
  ConstEnv inner = env;
  inner.emplace_back(dynamic_cast<const Var*>(loop->variable)->name, *first);
  auto visit = [&](long long k) {
    inner.back().second = *first + k * *step;
    for (const ASTNode* sub : loop->items)
      check_data_bounds(sub, inner, at, corners);
  };
  visit(0);
  if (trips > 1) visit(trips - 1);
  if (corners) return;
  for (long long k = 1; k < trips - 1 and mDataBudget > 0; ++k)
    visit(k);
}

// The typed runs of values a DATA list item takes; nullopt when not known
// statically or when the step budget runs out.
s::optional<s::vector<DataRun>> Parser::data_runs(
    const ASTNode* item,
    const ConstEnv& env,
    const Token& at)
{
  if (--mDataBudget < 0) return s::nullopt;
  auto single = [](long long n, FunType type) {
    return s::optional<s::vector<DataRun>>(
        s::vector<DataRun>{DataRun{n, nullptr, numeric_size(type),
                                   type.type}});
  };
  if (auto* v = dynamic_cast<const Var*>(item)) {
    auto sym = mSymbols->find(v->name);
    if (not sym or not sym->get().is_array()) return single(1, v->rtype);
    s::optional<long long> n = array_size(sym->get(), at);
    if (not n) return s::nullopt;
    return single(*n, v->rtype);
  }
  if (auto* e = dynamic_cast<const Indexing*>(item))
    return single(1, e->rtype);
  if (auto* sub = dynamic_cast<const Substring*>(item))
    return single(1, sub->rtype);
  auto* loop = dynamic_cast<const ImpliedDo*>(item);
  if (loop == nullptr) return s::nullopt;
  s::optional<long long> first = const_int(loop->first, at, env);
  s::optional<long long> last = const_int(loop->last, at, env);
  s::optional<long long> step = loop->step ? const_int(loop->step, at, env)
                                           : 1;
  if (not first or not last or not step or *step == 0) return s::nullopt;
  long long trips = 0;
  if (__builtin_sub_overflow(*last, *first, &trips) or
      __builtin_add_overflow(trips, *step, &trips))
    return s::nullopt;
  trips = s::max(0LL, trips / *step);
  ConstEnv inner = env;
  inner.emplace_back(dynamic_cast<const Var*>(loop->variable)->name,
                     s::nullopt);
  auto items_runs = [&]() -> s::optional<s::vector<DataRun>> {
    s::vector<DataRun> runs;
    for (const ASTNode* sub : loop->items) {
      s::optional<s::vector<DataRun>> more = data_runs(sub, inner, at);
      if (not more) return s::nullopt;
      append_runs(runs, *more);
    }
    return runs;
  };
  s::vector<DataRun> runs;
  // counted once when the counts do not depend on the variable
  s::optional<s::vector<DataRun>> per_trip = items_runs();
  if (per_trip) {
    if (per_trip->size() == 1) {
      DataRun run = per_trip->front();
      if (__builtin_mul_overflow(run.count, trips, &run.count))
        return s::nullopt;
      return s::vector<DataRun>{run};
    }
    if (per_trip->size() * static_cast<s::size_t>(trips) > MAX_DATA_RUNS)
      return s::nullopt;
    for (long long k = 0; k < trips; ++k)
      append_runs(runs, *per_trip);
    return runs;
  }
  for (long long k = 0; k < trips; ++k) {
    inner.back().second = *first + k * *step;
    s::optional<s::vector<DataRun>> more = items_runs();
    if (not more) return s::nullopt;
    append_runs(runs, *more);
  }
  return runs;
}

// Checks one nlist /clist/ pair: subscripts and implied-DO limits, element
// bounds, and, when both lists are known statically, their counts and the
// types the values initialize.
void Parser::check_data_lists(
    const s::vector<s::unique_ptr<ASTNode>>& variables,
    const s::vector<s::unique_ptr<ASTNode>>& values,
    const Token& at)
{
  for (const s::unique_ptr<ASTNode>& v : variables)
    check_data_item(v.get(), {}, at);
  // a pass gets its own budget, capped by what the unit has left but never
  // below MIN_DATA_BUDGET, so small DATA lists are still checked once the
  // unit's steps are spent
  auto pass = [&](long long budget, auto&& run) {
    long long given = s::min(budget, s::max(mUnit.data_steps,
                                            MIN_DATA_BUDGET));
    mDataBudget = given;
    run();
    mUnit.data_steps = s::max(
        0LL, mUnit.data_steps - (given - s::max(mDataBudget, 0LL)));
  };
  // corners first, per item, so a full pass that spends its budget in the
  // first outer trips still leaves every last trip checked
  for (const s::unique_ptr<ASTNode>& v : variables)
    pass(CORNER_BUDGET, [&] { check_data_bounds(v.get(), {}, at, true); });
  pass(DATA_BUDGET, [&] {
    for (const s::unique_ptr<ASTNode>& v : variables)
      check_data_bounds(v.get(), {}, at, false);
  });
  s::vector<DataRun> vars;
  bool known = true;
  pass(DATA_BUDGET, [&] {
    for (const s::unique_ptr<ASTNode>& v : variables) {
      s::optional<s::vector<DataRun>> runs = data_runs(v.get(), {}, at);
      if (runs) append_runs(vars, *runs);
      else known = false;
    }
  });
  s::vector<DataRun> vals;
  for (const s::unique_ptr<ASTNode>& v : values) {
    const ASTNode* value = v.get();
    long long count = 1;
    if (auto* rep = dynamic_cast<const Repeat*>(value)) {
      s::optional<long long> n = const_int(rep->count, at);
      if (not n) known = false;
      count = n.value_or(0);
      value = rep->value;
    }
    FunType type = node_type(value);
    append_runs(vals, {DataRun{count, value, numeric_size(type), type.type,
                               is_hollerith(value), is_boz(value)}});
  }
  if (not known) return;
  long long nvars = 0;
  long long nvalues = 0;
  for (const DataRun& run : vars)
    if (__builtin_add_overflow(nvars, run.count, &nvars)) return;
  for (const DataRun& run : vals)
    if (__builtin_add_overflow(nvalues, run.count, &nvalues)) return;
  if (nvars != nvalues)
    error(at, nvalues > nvars
                  ? "DATA statement has more values than variables"
                  : "DATA statement has more variables than values");
  s::size_t i = 0;
  s::size_t j = 0;
  long long left_var = vars.empty() ? 0 : vars[0].count;
  long long left_val = vals.empty() ? 0 : vals[0].count;
  while (i < vars.size() and j < vals.size()) {
    if (left_var == 0) {
      if (++i < vars.size()) left_var = vars[i].count;
      continue;
    }
    if (left_val == 0) {
      if (++j < vals.size()) left_val = vals[j].count;
      continue;
    }
    if (not data_compatible(vars[i].type, vals[j]))
      error(at, "incompatible types in DATA statement: " +
            s::string(vals[j].boz ? "BOZ" : type_keyword(vals[j].type)) +
            " value for " +
            type_keyword(vars[i].type) + " variable");
    // gfortran: "Arithmetic overflow converting INTEGER(4) to INTEGER(2)"
    if (vals[j].value != nullptr and vars[i].type != TY::UNKNOWN)
      check_const_range(vals[j].value, FunType(vars[i].type, vars[i].size),
                        at, "DATA");
    long long n = s::min(left_var, left_val);
    left_var -= n;
    left_val -= n;
  }
}

} // namespace f77i
