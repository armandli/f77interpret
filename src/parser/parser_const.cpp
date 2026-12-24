#include <parser.h>

#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include <algorithm>
#include <bit>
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

// The kind a DATA run keeps: INTEGER and REAL values are range checked
// against it; other types do not split runs by length.
s::size_t numeric_size(FunType type) {
  return type.type == TY::INTEGER or type.type == TY::REAL ? type.size : 0;
}

// v wrapped around into the INTEGER kind of type (two's complement)
long long wrapped(long long v, FunType type) {
  return sign_extended(static_cast<unsigned long long>(v),
                       integer_kind(type));
}

// "(re, im)" with both parts zero
bool is_zero_complex(const ASTNode* node) {
  auto* lit = dynamic_cast<const Lit*>(node);
  if (lit == nullptr or lit->type.type != TY::COMPLEX) return false;
  s::string text(lit->value);
  for (char& c : text)
    if (c == '(' or c == ')' or c == ',') c = ' ';
    else if (c == 'd' or c == 'D') c = 'E';
  char* end = nullptr;
  double re = s::strtod(text.c_str(), &end);
  double im = s::strtod(end, nullptr);
  return re == 0 and im == 0;
}

// REAL intrinsics of constant arguments in double precision; nullopt for a
// name not folded or a result that is not finite (SQRT(-1.0), LOG(0.0):
// gfortran reports those, here the interpreter does).
s::optional<double> fold_real(s::string_view name, s::span<const double> x) {
  using Unary = double (*)(double);
  static const umap<s::string_view, Unary> unary = {
    {"REAL", [](double v) { return v; }}, {"FLOAT", [](double v) { return v; }},
    {"SNGL", [](double v) { return v; }}, {"DBLE", [](double v) { return v; }},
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
  double out = 0;
  if (x.size() == 1) {
    auto it = unary.find(name);
    if (it == unary.end()) return s::nullopt;
    out = it->second(x[0]);
  } else if (name.starts_with("MAX") or name.starts_with("AMAX") or
             name.starts_with("DMAX")) {
    out = *s::max_element(x.begin(), x.end());
  } else if (name.starts_with("MIN") or name.starts_with("AMIN") or
             name.starts_with("DMIN")) {
    out = *s::min_element(x.begin(), x.end());
  } else if (x.size() != 2) {
    return s::nullopt;
  } else if (name == "ATAN2" or name == "DATAN2" or name == "ATAN") {
    out = s::atan2(x[0], x[1]);
  } else if (name == "MOD" or name == "AMOD" or name == "DMOD") {
    out = s::fmod(x[0], x[1]);
  } else if (name == "SIGN" or name == "DSIGN") {
    out = s::copysign(s::fabs(x[0]), x[1]);
  } else if (name == "DIM" or name == "DDIM") {
    out = x[0] > x[1] ? x[0] - x[1] : 0;
  } else if (name == "DPROD") {
    out = x[0] * x[1];
  } else {
    return s::nullopt;
  }
  if (not s::isfinite(out)) return s::nullopt;
  return out;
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
    if (inquiry(*c)) return nullptr;
    if (not intrinsic_of(c->name, resolve(c->name))) return node;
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
    // PARAMETER (I = IAND(5, 3)), which gfortran folds
    if (any_intrinsic_of(c->name, resolve(c->name)))
      return "intrinsic " + quoted(c->name) + " is not supported in a "
             "constant expression";
    return quoted(c->name) + " is not an intrinsic function";
  }
  if (auto* i = dynamic_cast<const Indexing*>(node))
    return "array element of " + quoted(i->variable->name) +
           " is not a constant";
  return "not a constant expression";
}

// Value of an INTEGER constant expression: literals, INTEGER PARAMETERs,
// names bound in env, + - * / **, and INTEGER intrinsics of constants.
// nullopt for anything else; a result outside its INTEGER kind's range is
// an error at at, as in gfortran.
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
    s::size_t n = leading_number(lit->value);
    if (n > INT32_MAX) int_overflow(at, default_size(TY::INTEGER));
    return static_cast<long long>(n);
  }
  // a REAL, DOUBLE, ... operation is not folded here: without the check
  // INT(REAL(...) + 0.5) nested n deep would fold its argument both here
  // and in const_real at every level, 2**n times
  if (auto* u = dynamic_cast<const UnaryOp*>(node)) {
    if (not integer_or_unknown(u->rtype)) return s::nullopt;
    s::optional<long long> x = const_int(u->expr, at, env);
    if (not x or u->op == UOP::NOT) return s::nullopt;
    if (u->op == UOP::POS) return x;
    long long out = 0;
    __builtin_sub_overflow(0LL, *x, &out);
    return wrapped(out, u->rtype);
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
  // + - * / wrap around in the operation's kind, as in gfortran
  // -std=legacy (PARAMETER (I = 2147483647 + 1) is -2147483648) and at run
  // time; the builtins leave the result modulo 2**64, whose low bits are
  // the wrapped value
  long long out = 0;
  bool overflowed = false;
  switch (op.op) {
  case BOP::ADD:
    __builtin_add_overflow(*l, *r, &out);
    return wrapped(out, op.rtype);

  case BOP::SUB:
    __builtin_sub_overflow(*l, *r, &out);
    return wrapped(out, op.rtype);

  case BOP::MUL:
    __builtin_mul_overflow(*l, *r, &out);
    return wrapped(out, op.rtype);

  case BOP::DIV:
    if (*r == 0) error(at, "division by zero in a constant expression");
    out = *l == INT64_MIN and *r == -1 ? INT64_MIN : *l / *r;
    return wrapped(out, op.rtype);

  // gfortran: "Result of exponentiation exceeds the range of INTEGER(4)"
  case BOP::POW:
    if (*l == 0 or *l == 1) {
      if (*l == 0 and *r < 0)
        error(at, "division by zero in a constant expression");
      out = *r == 0 ? 1 : *l;
    } else if (*l == -1) {
      out = *r % 2 == 0 ? 1 : -1;
    } else if (*r < 0) {
      out = 0;  // 1 / l**|r| truncates to 0
    } else {
      out = 1;
      for (long long i = 0; i < *r and not overflowed; ++i)
        overflowed = __builtin_mul_overflow(out, *l, &out);
    }

  break; default:
    return s::nullopt;
  }
  if (overflowed or not fits_integer_kind(out, integer_kind(op.rtype)))
    int_overflow(at, integer_kind(op.rtype));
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
    s::string text(lit->value);
    for (char& c : text)
      if (c == 'd' or c == 'D') c = 'E';
    double d = s::strtod(text.c_str(), nullptr);
    // a default REAL constant has float precision (2147483647.9 is
    // 2147483648.0)
    if (lit->type.type == TY::REAL and lit->type.size == 4)
      return to_float(d);
    return d;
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
        (c->rtype.type != TY::REAL and c->rtype.type != TY::DOUBLE) or
        not intrinsic_of(c->name, resolve(c->name)))
      return s::nullopt;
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
    // a KIND argument already sized rtype (REAL(1, 8) is DOUBLE
    // PRECISION, REAL(1D39, 4) overflows REAL): fold the arguments before it
    s::size_t kind = find_intrinsic(name)->get().kind_index;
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
    s::optional<double> out = fold_real(name, x);
    if (out and c->rtype.type == TY::REAL and c->rtype.size == 4) {
      // gfortran: "Arithmetic overflow converting REAL(8) to REAL(4)" for
      // REAL(1.0D300), SNGL(1.0D300)
      if (s::isinf(to_float(*out)))
        error(at, "constant expression exceeds the range of REAL");
      return to_float(*out);
    }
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
// not known or a negative base has a REAL exponent.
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

  // gfortran: "Arithmetic overflow" for 0.0**(-1); a negative base with a
  // REAL exponent ("Raising a negative REAL to a REAL power is
  // prohibited") is left to the interpreter
  break; case BOP::POW:
    if (*l == 0 and *r < 0)
      error(at, "division by zero in a constant expression");
    if (*l < 0 and node_type(op.right).type != TY::INTEGER)
      return s::nullopt;
    out = s::pow(*l, *r);

  break; default:
    return s::nullopt;
  }
  if (op.rtype.type == TY::REAL and op.rtype.size == 4) return to_float(out);
  return out;
}

// Division by a constant zero anywhere in node, also where the quotient is
// not folded (COMPLEX, relational operands, after **); gfortran reports it.
void Parser::check_const_division(const ASTNode* node, const Token& at) const {
  if (auto* u = dynamic_cast<const UnaryOp*>(node)) {
    check_const_division(u->expr, at);
  } else if (dynamic_cast<const BinaryOp*>(node) != nullptr) {
    fold_left_chain(
        node, [](const BinaryOp&) { return true; },
        [&](const ASTNode* n) {
          check_const_division(n, at);
          return true;
        },
        [&](const BinaryOp& b, bool) {
          check_const_division(b.right, at);
          s::optional<double> divisor =
              b.op == BOP::DIV ? const_real(b.right, at) : s::nullopt;
          if ((divisor and *divisor == 0) or
              (b.op == BOP::DIV and zero_complex(b.right, at)))
            error(at, "division by zero in a constant expression");
          return true;
        });
  } else if (auto* c = dynamic_cast<const Call*>(node)) {
    for (const ASTNode* arg : c->arguments)
      check_const_division(arg, at);
  }
}

// A COMPLEX constant (0.0, 0.0): a literal, a PARAMETER with that value,
// a signed one, or CMPLX / DCMPLX of zeros.
bool Parser::zero_complex(const ASTNode* node, const Token& at) const {
  while (true) {
    if (auto* u = dynamic_cast<const UnaryOp*>(node)) {
      node = u->expr;
    } else if (auto* v = dynamic_cast<const Var*>(node)) {
      auto sym = mSymbols->find(v->name);
      if (not sym or not sym->get().is_param() or
          sym->get().type.type != TY::COMPLEX)
        return false;
      node = sym->get().param->value;
    } else {
      break;
    }
  }
  if (auto* c = dynamic_cast<const Call*>(node)) {
    s::string name = SymbolTable::key(c->name);
    if ((name != "CMPLX" and name != "DCMPLX") or c->arguments.empty() or
        not intrinsic_of(c->name, resolve(c->name)))
      return false;
    // the parts, not a KIND argument; CMPLX(0.0, KIND=8) omits the second
    s::size_t parts = s::min<s::size_t>(c->arguments.size(), 2);
    for (s::size_t i = 0; i < parts; ++i) {
      const ASTNode* arg = c->arguments[i];
      if (arg == nullptr) continue;
      s::optional<double> x = const_real(arg, at);
      if (not x or *x != 0) return false;
    }
    return true;
  }
  return is_zero_complex(node);
}

// Division by a constant zero in an executable statement (gfortran:
// "Division by zero"): only a quotient whose operands are both constant
// (gfortran accepts Y/0.0); constant powers and intrinsic references are
// folded, which reports 0.0**(-1) and MOD(1, 0). Returns whether node is a
// constant expression.
bool Parser::scan_division(const ASTNode* node, const Token& at) const {
  if (dynamic_cast<const Lit*>(node) != nullptr) return true;
  if (auto* v = dynamic_cast<const Var*>(node)) {
    auto sym = mSymbols->find(v->name);
    return sym and sym->get().is_param();
  }
  if (auto* u = dynamic_cast<const UnaryOp*>(node))
    return scan_division(u->expr, at);
  if (dynamic_cast<const BinaryOp*>(node) != nullptr) {
    return fold_left_chain(
        node, [](const BinaryOp&) { return true; },
        [&](const ASTNode* n) { return scan_division(n, at); },
        [&](const BinaryOp& b, bool left) {
          bool right = scan_division(b.right, at);
          if (not left or not right) return false;
          if (b.op == BOP::DIV) {
            s::optional<double> divisor = const_real(b.right, at);
            if ((divisor and *divisor == 0) or zero_complex(b.right, at))
              error(at, "division by zero in a constant expression");
          } else if (b.op == BOP::POW) {
            // 0**(-1), 0.0**(-1)
            if (b.rtype.type == TY::INTEGER) const_int(&b, at);
            else const_real(&b, at);
          }
          return true;
        });
  }
  if (auto* c = dynamic_cast<const Call*>(node)) {
    bool constant = intrinsic_of(c->name, resolve(c->name)).has_value();
    for (const ASTNode* arg : c->arguments)
      if (arg != nullptr) constant = scan_division(arg, at) and constant;
    constant = constant or inquiry(*c);
    if (constant and c->rtype.type == TY::INTEGER) const_int(node, at);
    else if (constant) const_real(node, at);
    return constant;
  }
  if (auto* e = dynamic_cast<const Indexing*>(node)) {
    for (const ASTNode* index : e->indexes->indexes)
      scan_division(index, at);
  } else if (auto* sub = dynamic_cast<const Substring*>(node)) {
    scan_division(sub->target, at);
    if (sub->first != nullptr) scan_division(sub->first, at);
    if (sub->last != nullptr) scan_division(sub->last, at);
  }
  return false;
}

// A constant value converted to target must fit it, as gfortran checks
// assignments, DATA values and PARAMETERs: "Arithmetic overflow converting
// INTEGER(4) to INTEGER(2)", "... REAL(4) to INTEGER(2)", "... REAL(8) to
// REAL(4)". Hollerith and BOZ values are bit patterns and always fit; a
// value that does not fold is left to the interpreter.
void Parser::check_const_range(
    const ASTNode* value,
    FunType target,
    const Token& at,
    s::string_view what) const
{
  if (is_hollerith(value) or is_boz(value)) return;
  FunType type = node_type(value);
  s::string range = " exceeds the range of " + type_text(target);
  if (target.type == TY::INTEGER and type.type == TY::INTEGER) {
    s::optional<long long> n = const_int(value, at);
    if (n and not fits_integer_kind(*n, target.size))
      error(at, s::string(what) + " value " + s::to_string(*n) + range);
  } else if (target.type == TY::INTEGER and real_or_integer(type.type)) {
    s::optional<double> r = const_real(value, at);
    if (r and not truncated(*r, target.size))
      error(at, s::string(what) + " value" + range);
  } else if (target.type == TY::REAL and target.size == 4 and
             (type.type == TY::REAL or type.type == TY::DOUBLE) and
             type.size > 4) {
    // a REAL*8 or REAL*16 value past the largest REAL*4
    s::optional<double> r = const_real(value, at);
    if (r and s::isfinite(*r) and s::isinf(to_float(*r)))
      error(at, s::string(what) + " value" + range);
  }
}

// The value of a LEN or KIND reference that depends only on its argument's
// type, which need not be constant (gfortran: LEN(C) of a fixed-length C,
// KIND(X)); nullopt for any other reference, an unknown type or length.
s::optional<long long> Parser::inquiry(const Call& call) const {
  bool len = same_name(call.name, "LEN");
  if ((not len and not same_name(call.name, "KIND")) or
      call.arguments.empty() or not resolve(call.name).may_be_intrinsic)
    return s::nullopt;
  FunType type = node_type(call.arguments[0]);
  if (len and (type.type != TY::CHARACTER or type.varlen)) return s::nullopt;
  if (len) return static_cast<long long>(type.size);
  switch (type.type) {
  case TY::UNKNOWN: case TY::VOID:
    return s::nullopt;

  case TY::CHARACTER:
    return 1;

  case TY::COMPLEX:
    return static_cast<long long>(type.size / 2);

  default:
    return static_cast<long long>(type.size);
  }
}

// INTEGER intrinsics of constant arguments, as gfortran folds them in
// PARAMETER values, lengths and repeat counts: MAX, MIN, MOD, ABS, SIGN,
// DIM (and their INTEGER specific names), LEN, KIND, ICHAR of a
// one-character constant, INT and NINT of a constant.
s::optional<long long> Parser::fold_intrinsic(
    const Call& call,
    const Token& at,
    const ConstEnv& env) const
{
  if (s::optional<long long> value = inquiry(call)) {
    // gfortran: "Result of LEN overflows its kind"
    if (not fits_integer_kind(*value, integer_kind(call.rtype)))
      int_overflow(at, integer_kind(call.rtype));
    return value;
  }
  if (not intrinsic_of(call.name, resolve(call.name))) return s::nullopt;
  s::string name = SymbolTable::key(call.name);
  const s::vector<ASTNode*>& args = call.arguments;
  if (args.empty() or name == "LEN") return s::nullopt;
  if (name == "ICHAR") {
    const ASTNode* arg = args[0];
    while (auto* v = dynamic_cast<const Var*>(arg)) {
      auto sym = mSymbols->find(v->name);
      if (not sym or not sym->get().is_param()) return s::nullopt;
      arg = sym->get().param->value;
    }
    auto* lit = dynamic_cast<const Lit*>(arg);
    if (lit == nullptr or lit->type.type != TY::CHARACTER or
        lit->type.size != 1 or is_hollerith(lit))
      return s::nullopt;
    return static_cast<unsigned char>(lit->value[1]);
  }
  if (name == "INT" or name == "IFIX" or name == "IDINT" or name == "NINT" or
      name == "IDNINT") {
    // the result kind, from a KIND argument (call_type): INT(Z'FFFF', 2)
    // takes the low 16 bits, -1; INT(Z'100000001', 8) all 64 (ADR-041)
    s::size_t kind = integer_kind(call.rtype);
    if (is_boz(args[0])) {
      return sign_extended(
          boz_bits(static_cast<const Lit*>(args[0])->value), kind);
    }
    // one of the two folds, by the argument's type: trying both would
    // double the work at every nesting level
    if (integer_or_unknown(node_type(args[0]))) {
      s::optional<long long> n = const_int(args[0], at, env);
      if (n and not fits_integer_kind(*n, kind)) int_overflow(at, kind);
      return n;
    }
    s::optional<double> r = const_real(args[0], at);
    if (not r) return s::nullopt;
    s::optional<long long> v =
        truncated(name.ends_with("NINT") ? s::round(*r) : *r, kind);
    if (not v) int_overflow(at, kind);
    return v;
  }
  s::vector<long long> values;
  for (const ASTNode* arg : args) {
    s::optional<long long> n = const_int(arg, at, env);
    if (not n) return s::nullopt;
    values.push_back(*n);
  }
  long long a = values[0];
  long long b = values.size() > 1 ? values[1] : 0;
  if (name == "MAX" or name == "MAX0")
    return *s::max_element(values.begin(), values.end());
  if (name == "MIN" or name == "MIN0")
    return *s::min_element(values.begin(), values.end());
  // gfortran: "Result of IABS overflows its kind", "Result of DIM
  // overflows its kind"; SIGN wraps around like the operators
  s::size_t kind = integer_kind(call.rtype);
  auto fitting = [&](long long v) {
    if (not fits_integer_kind(v, kind))
      int_overflow(at, kind);
    return v;
  };
  long long minus_a = 0;
  __builtin_sub_overflow(0LL, a, &minus_a);
  long long abs_a = a < 0 ? minus_a : a;
  if (values.size() == 1 and (name == "ABS" or name == "IABS"))
    return fitting(abs_a);
  if (values.size() != 2) return s::nullopt;
  if (name == "MOD") {
    if (b == 0) error(at, "MOD argument P must not be zero");
    return b == -1 ? 0 : a % b;
  }
  if (name == "SIGN" or name == "ISIGN")
    return wrapped(b >= 0 ? abs_a : -abs_a, call.rtype);
  long long diff = 0;
  __builtin_sub_overflow(a, b, &diff);
  if (name == "DIM" or name == "IDIM") return a > b ? fitting(diff) : 0;
  return s::nullopt;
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
