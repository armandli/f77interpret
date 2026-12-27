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

#include <constant_value.h>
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
// kind_free_int tries at most this many KIND arguments not folded, each with
// every kind, in an expression of at most this many nodes
constexpr s::size_t MAX_OPEN_KINDS = 3;
constexpr s::size_t MAX_OPEN_NODES = 64;

// Kind whose range an INTEGER result must fit: its own, default for
// anything else. One of UNKNOWN type (INT(N, KIND) with a KIND not folded
// here) must fit the largest; the interpreter checks it against its own.
s::size_t integer_kind(FunType type) {
  if (type.type == TY::UNKNOWN) return 8;
  return type.type == TY::INTEGER ? type.size : default_size(TY::INTEGER);
}

// const_int folds only INTEGER operations; UNKNOWN ones may still be
// INTEGER
bool integer_or_unknown(FunType type) {
  return type.type == TY::INTEGER or type.type == TY::UNKNOWN;
}

// Whether two constant expressions are written alike: KIND arguments with one
// value.
bool same_expr(const ASTNode* a, const ASTNode* b) {
  if (a == nullptr or b == nullptr) return a == b;
  if (auto* x = dynamic_cast<const Lit*>(a)) {
    auto* y = dynamic_cast<const Lit*>(b);
    return y != nullptr and x->value == y->value;
  }
  if (auto* x = dynamic_cast<const Var*>(a)) {
    auto* y = dynamic_cast<const Var*>(b);
    return y != nullptr and same_name(x->name, y->name);
  }
  if (auto* x = dynamic_cast<const UnaryOp*>(a)) {
    auto* y = dynamic_cast<const UnaryOp*>(b);
    return y != nullptr and x->op == y->op and same_expr(x->expr, y->expr);
  }
  if (auto* x = dynamic_cast<const Call*>(a)) {
    auto* y = dynamic_cast<const Call*>(b);
    return y != nullptr and same_name(x->name, y->name) and
           s::ranges::equal(x->arguments, y->arguments, same_expr);
  }
  return false;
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

// re and im as the parts of a value of type, a COMPLEX one; nullopt when
// either is unknown (rounded).
s::optional<s::complex<double>> rounded_parts(
    double re,
    double im,
    FunType type)
{
  FunType part = real_of_size(type.size / 2);
  s::array<double, 2> x{re, im};
  s::optional<double> r = rounded(re, part, x);
  s::optional<double> i = rounded(im, part, x);
  if (not r or not i) return s::nullopt;
  return s::complex(*r, *i);
}

// + - and * of COMPLEX operations are folded, / and ** are not
bool folds_complex(const BinaryOp& op) {
  return op.rtype.type == TY::COMPLEX and
         (op.op == BOP::ADD or op.op == BOP::SUB or op.op == BOP::MUL);
}

// The value of a REAL or DOUBLE PRECISION constant.
s::optional<double> literal_value(const Lit& lit) {
  // a default REAL constant has float precision (2147483647.9 is
  // 2147483648.0); 1.0E-400_16 is no zero
  s::string_view digits =
      lit.value.substr(0, lit.value.find_first_of("EeDd_"));
  bool zero = digits.find_first_of("123456789") == s::string_view::npos;
  return rounded(real_text(lit.value), lit.type,
                 s::array<double, 1>{zero ? 0.0 : 1.0});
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

// INT, NINT and the other intrinsics that convert one number to INTEGER
bool is_int_conversion(s::string_view name) {
  for (s::string_view conversion : {"INT", "NINT", "IFIX", "IDINT", "IDNINT",
                                    "INT2", "INT8", "FLOOR", "CEILING"})
    if (same_name(name, conversion)) return true;
  return false;
}

// x as conversion name rounds it, before it is truncated
double whole_part(s::string_view name, double x) {
  if (same_name(name, "NINT") or same_name(name, "IDNINT"))
    return s::round(x);
  if (same_name(name, "FLOOR")) return s::floor(x);
  return same_name(name, "CEILING") ? s::ceil(x) : x;
}

// a constant or a variable's name
bool is_leaf(const ASTNode* node) {
  return dynamic_cast<const Var*>(node) != nullptr or
         dynamic_cast<const Lit*>(node) != nullptr;
}

// Trips of a DO from first to last by step (F77 11.10.3); nullopt past 64
// bits.
s::optional<long long> trip_count(
    long long first,
    long long last,
    long long step)
{
  long long n = 0;
  if (__builtin_sub_overflow(last, first, &n) or
      __builtin_add_overflow(n, step, &n) or (n == INT64_MIN and step == -1))
    return s::nullopt;
  return s::max(0LL, n / step);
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
    return sym and sym->get().is_param() and not sym->get().is_array()
        ? nullptr : node;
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
    if (c->known != nullptr) return nullptr;
    auto intrinsic = any_intrinsic_of(c->name, resolve(c->name));
    if (not intrinsic) return node;
    // one search for the value of the whole reference, not one for each of
    // those in its arguments
    const Token* at = s::exchange(mConstantAt, nullptr);
    const ASTNode* bad = constant_inquiry(*c, *intrinsic) ? nullptr : node;
    if (bad != nullptr and intrinsic->get().constant) {
      bad = nullptr;
      for (const ASTNode* arg : c->arguments)
        if (bad = non_constant(arg, env); bad != nullptr) break;
    }
    mConstantAt = at;
    return bad != nullptr and find_value(*c, env) ? nullptr : bad;
  }
  if (auto* sub = dynamic_cast<const Substring*>(node)) {
    if (const ASTNode* bad = non_constant(sub->target, env)) return bad;
    if (const ASTNode* bad = non_constant(sub->first, env)) return bad;
    return non_constant(sub->last, env);
  }
  // an element of a PARAMETER
  if (not node->is_param_element()) return node;
  auto* element = static_cast<const Indexing*>(node);
  if (has_triplet(*element)) return node;
  for (const ASTNode* index : element->indexes->indexes)
    if (const ASTNode* bad = non_constant(index, env)) return bad;
  // a subscript outside the bounds is an error where a constant must be
  if (mConstantAt != nullptr) param_element(*element, *mConstantAt, env);
  return nullptr;
}

// The value of an element of a PARAMETER; nullopt if a subscript is not known
// or, unless at is where a constant must be, outside the bounds.
s::optional<ConstantValue> Parser::param_element(
    const Indexing& element,
    const Token& at,
    const ConstEnv& env) const
{
  if (not element.constant) return s::nullopt;
  auto sym = mSymbols->find(element.variable->name);
  const ConstantArray& array = *sym->get().param->array;
  const s::vector<ASTNode*>& indexes = element.indexes->indexes;
  if (indexes.size() != array.dims.size())
    error(at, "the array " + quoted(element.variable->name) + " has " +
          s::to_string(array.dims.size()) + " dimensions");
  s::size_t i = 0;
  s::size_t stride = 1;
  for (s::size_t d = 0; d < indexes.size(); ++d) {
    s::optional<long long> index;
    if (FunType type = node_type(indexes[d]); type.type == TY::INTEGER)
      index = const_int(indexes[d], at, env);
    else if (s::optional<double> x = const_real(indexes[d], at))
      index = truncated(*x, 8);
    if (not index) return s::nullopt;
    auto [lower, upper] = array.dims[d];
    if (*index < lower or *index > upper) {
      if (mConstantAt == nullptr) return s::nullopt;
      error(at, "the subscript " + s::to_string(*index) + " of the PARAMETER " +
            quoted(element.variable->name) + " is outside " +
            s::to_string(lower) + ":" + s::to_string(upper));
    }
    i += static_cast<s::size_t>(*index - lower) * stride;
    stride *= static_cast<s::size_t>(upper - lower + 1);
  }
  if (array.count == 0) return s::nullopt;
  return element_value(array, i);
}

const ASTNode* Parser::not_constant(
    const ASTNode* node,
    const Token& at,
    const ConstEnv& env) const
{
  const Token* outer = s::exchange(mConstantAt, &at);
  const ASTNode* bad = non_constant(node, env);
  mConstantAt = outer;
  return bad;
}

// Whether there is an array in the arguments of an intrinsic function in expr,
// or a function that makes one. The value of an inquiry about a whole array,
// SIZE(A), is known without find_value if it is constant.
bool Parser::uses_arrays(const ASTNode& expr) const {
  s::vector<const ASTNode*> todo{&expr};
  while (not todo.empty()) {
    const ASTNode* node = todo.back();
    todo.pop_back();
    if (is_section(node) or node->is_constructor()) return true;
    if (auto* c = dynamic_cast<const Call*>(node);
        c != nullptr and is_shape_inquiry(c->name) and
        dynamic_cast<const Var*>(c->arguments[0]) != nullptr and
        any_intrinsic_of(c->name, resolve(c->name))) {
      // without DIM it is an array, but for SIZE
      bool whole = c->arguments.size() < 2 or c->arguments[1] == nullptr;
      if (whole and (same_name(c->name, "LBOUND") or
                     same_name(c->name, "UBOUND")))
        return true;
      for (const ASTNode* arg : s::span(c->arguments).subspan(1))
        if (arg != nullptr) todo.push_back(arg);
      continue;
    }
    if (auto* v = dynamic_cast<const Var*>(node)) {
      if (mSymbols->is_array(v->name)) return true;
    } else if (auto* c = dynamic_cast<const Call*>(node)) {
      if (c->known == nullptr and not array_dummies(c->name).empty() and
          any_intrinsic_of(c->name, resolve(c->name)))
        return true;
    }
    for (const ASTNode* part : operands(node))
      if (part != nullptr) todo.push_back(part);
  }
  return false;
}

// Where a constant must be: finds the value of a reference that has arrays in
// it, SUM(SHAPE(A)), and keeps it in the node. False if it has none. One that
// depends on the variable of an implied DO is left to the compiler.
bool Parser::find_value(const Call& call, const ConstEnv& loops) const {
  if (mConstantAt == nullptr or mBoundCut != nullptr or
      not mTriedTypes.empty() or not uses_arrays(call))
    return false;
  const Token& at = *mConstantAt;
  bool varies = false;
  ConstantEnv env = constant_env(at, [&](s::string_view name) {
    bool found = s::ranges::any_of(loops, [name](const auto& loop) {
      return same_name(loop.first, name);
    });
    varies = varies or found;
    return found ? s::optional(1LL) : s::nullopt;
  });
  try {
    s::optional<ConstantValue> value = constant_value(call, env);
    if (not value or mBoundCut != nullptr) return false;
    if (not varies)
      call.known = s::make_unique<const ConstantValue>(s::move(*value));
  } catch (const compile_error& e) {
    if (not varies) error(at, e.what());
  }
  return true;
}

// What the compiler needs of the unit; loop has the values of the variables
// of implied DOs in DATA.
ConstantEnv Parser::constant_env(
    const Token& at,
    s::function<s::optional<long long>(s::string_view)> loop) const
{
  return ConstantEnv{
      *mSymbols,
      [this, &at](const ASTNode* bound) { return bound_value(bound, at); },
      s::move(loop)};
}

// The first variable in node that is no PARAMETER.
const Var* Parser::find_no_param(const ASTNode* node) const {
  return find_variable(node, [this](const Var& var) {
    auto sym = mSymbols->find(var.name);
    return not sym or not sym->get().is_param();
  });
}

// Why node, which non_constant found, has no constant value.
s::string Parser::non_constant_reason(const ASTNode* node) const {
  if (is_section(node) or has_constructor(node))
    if (const Var* var = find_no_param(node))
      return quoted(var->name) + " is not a constant";
  if (is_section(node) or node->is_constructor())
    return s::string(is_section(node) ? "an array section"
                                      : "an array constructor") +
           " where a scalar constant is needed";
  if (auto* v = dynamic_cast<const Var*>(node)) {
    auto sym = mSymbols->find(v->name);
    if (sym and sym->get().is_constant_array())
      return quoted(v->name) + " is an array where a scalar constant is "
             "needed";
    return quoted(v->name) + " is not a constant";
  }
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
  if (auto known = folded(node)) return known->get().n;
  // a REAL, DOUBLE, ... operation is not folded here: without the check
  // INT(REAL(...) + 0.5) nested n deep would fold its argument both here
  // and in const_real at every level, 2**n times
  if (auto* u = dynamic_cast<const UnaryOp*>(node)) {
    if (not integer_or_unknown(u->rtype)) return s::nullopt;
    s::optional<long long> x = const_int(u->expr, at, env);
    if (not x or u->op == UOP::NOT) return s::nullopt;
    if (u->op != UOP::NEG) return x;
    // the literal of DATA I /-9223372036854775808_8/ holds 2**63 as INT64_MIN
    if (*x == INT64_MIN)
      return dynamic_cast<const Lit*>(u->expr) != nullptr ? x : s::nullopt;
    return -*x;
  }
  if (auto* c = dynamic_cast<const Call*>(node)) {
    if (c->known != nullptr)
      return c->known->type.type == TY::INTEGER
          ? s::optional<long long>(c->known->integer) : s::nullopt;
    if (not integer_or_unknown(c->rtype)) return s::nullopt;
    s::optional<long long> value = fold_intrinsic(*c, at, env);
    return value ? value : kind_free_int(c, at);
  }
  auto* b = dynamic_cast<const BinaryOp*>(node);
  if (b == nullptr) {
    if (not node->is_param_element()) return s::nullopt;
    auto* element = static_cast<const Indexing*>(node);
    if (element->rtype.type != TY::INTEGER) return s::nullopt;
    auto value = param_element(*element, at, env);
    return value ? s::optional<long long>(value->integer) : s::nullopt;
  }
  if (not integer_or_unknown(b->rtype)) return s::nullopt;
  return fold_left_chain(
      node, [](const BinaryOp& op) { return integer_or_unknown(op.rtype); },
      [&](const ASTNode* n) { return const_int(n, at, env); },
      [&](const BinaryOp& op, s::optional<long long> l) {
        if (not l) return l;
        return int_operation(op, l, const_int(op.right, at, env), at);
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
    FunType type = kind_type(&op);
    if (type.type == TY::UNKNOWN) return kind_free_int(&op, at);
    s::size_t kind = integer_kind(type);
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

// The type of node, that of the kind being tried by kind_free_int for one
// whose KIND argument is not folded.
FunType Parser::kind_type(const ASTNode* node) const {
  FunType type = node_type(node);
  if (type.type != TY::UNKNOWN or mTriedTypes.empty()) return type;
  auto it = mTriedTypes.find(node);
  return it == mTriedTypes.end() ? type : it->second;
}

// The nodes of node, operands before what uses them, without KIND arguments;
// none if there are more than MAX_OPEN_NODES or one whose type is UNKNOWN is
// not a reference or operation.
s::vector<const ASTNode*> Parser::open_nodes(const ASTNode* node) const {
  s::vector<const ASTNode*> out;
  s::vector<const ASTNode*> todo{node};
  while (not todo.empty()) {
    const ASTNode* n = todo.back();
    todo.pop_back();
    if (n == nullptr) continue;
    if (out.size() == MAX_OPEN_NODES) return {};
    out.push_back(n);
    auto* call = dynamic_cast<const Call*>(n);
    if (call != nullptr ? not any_intrinsic_of(call->name, resolve(call->name))
                        : node_type(n).type == TY::UNKNOWN and
                          dynamic_cast<const UnaryOp*>(n) == nullptr and
                          dynamic_cast<const BinaryOp*>(n) == nullptr)
      return {};
    const ASTNode* kind = call != nullptr ? kind_argument(*call) : nullptr;
    for (const ASTNode* part : operands(n))
      if (part != kind) todo.push_back(part);
  }
  s::ranges::reverse(out);
  return out;
}

// The KIND argument of a reference to an intrinsic, nullptr without one.
const ASTNode* Parser::kind_argument(const Call& call) const {
  s::size_t i =
      any_intrinsic_of(call.name, resolve(call.name))->get().kind_index;
  return i != 0 and i < call.arguments.size() ? call.arguments[i] : nullptr;
}

// The type of an UNKNOWN node of open_nodes when size is that of its KIND
// argument, 0 without one; those of its operands are in mTriedTypes.
FunType Parser::tried_type(const ASTNode* node, s::size_t size) const {
  if (auto* u = dynamic_cast<const UnaryOp*>(node)) return kind_type(u->expr);
  if (auto* b = dynamic_cast<const BinaryOp*>(node))
    return arith_type(kind_type(b->left), kind_type(b->right));
  auto* call = static_cast<const Call*>(node);
  const IntrinsicInfo& in =
      any_intrinsic_of(call->name, resolve(call->name))->get();
  if (size != 0)
    return in.fixed.type == TY::INTEGER ? FunType(TY::INTEGER, size)
                                        : FunType(TY::UNKNOWN);
  s::vector<FunType> types;
  for (const ASTNode* arg : call->arguments) types.push_back(kind_type(arg));
  // IAND(Z'F', J) has the type of J, as in call_type
  if (types.size() > 1 and is_boz(call->arguments[0])) types[0] = types[1];
  return intrinsic_result(in, types);
}

// Whether the arguments that must have one kind (IOR) have it when the types
// in mTriedTypes are those of the UNKNOWN nodes; node may be no reference.
bool Parser::same_kinds(const ASTNode* node) const {
  auto* call = dynamic_cast<const Call*>(node);
  if (call == nullptr) return true;
  const IntrinsicInfo& in =
      any_intrinsic_of(call->name, resolve(call->name))->get();
  s::size_t size = 0;
  for (s::size_t i = 0;
       i < s::min<s::size_t>(in.same_kind, call->arguments.size()); ++i) {
    const ASTNode* arg = call->arguments[i];
    if (arg == nullptr or is_boz(arg)) continue;
    s::size_t own = kind_type(arg).size;
    if (size != 0 and own != size) return false;
    size = own;
  }
  return true;
}

// Value of an INTEGER constant expression that const_int does not fold
// because of KIND arguments not folded here (EXPONENT(8.0)), if it is the
// same for every kind they may have: IBSET(INT(0, K), 2) is 4 for all,
// NOT(INT(0, K)) -1, ISHFT(INT(-1, K), -1) unknown. A kind for which the
// expression is an error does not count; an error for all is reported.
// const_int asks for each reference and power by itself, so its callers need
// this only for a whole expression (INT(Z'FF', K)*0).
s::optional<long long> Parser::kind_free_int(
    const ASTNode* node,
    const Token& at) const
{
  constexpr s::size_t SIZES[] = {1, 2, 4, 8};
  if (not mTriedTypes.empty() or mBoundCut != nullptr or
      not integer_or_unknown(node_type(node)))
    return s::nullopt;
  s::vector<const ASTNode*> args;
  // the UNKNOWN nodes, each with the number of its KIND argument in args
  s::vector<s::pair<const ASTNode*, s::optional<s::size_t>>> open;
  s::vector<const ASTNode*> nodes = open_nodes(node);
  for (const ASTNode* n : nodes) {
    if (node_type(n).type != TY::UNKNOWN) continue;
    open.emplace_back(n, s::nullopt);
    auto* call = dynamic_cast<const Call*>(n);
    const ASTNode* arg = call != nullptr ? kind_argument(*call) : nullptr;
    if (arg == nullptr) continue;
    s::size_t i = 0;
    while (i < args.size() and not same_expr(args[i], arg)) ++i;
    if (i == args.size()) args.push_back(arg);
    if (args.size() > MAX_OPEN_KINDS) return s::nullopt;
    open.back().second = i;
  }
  if (args.empty()) return s::nullopt;
  // The bounds of other arrays do not depend on the kinds tried: they are
  // folded first, errors in them reported once, and only looked up below.
  for (const ASTNode* n : nodes) {
    if (auto* v = dynamic_cast<const Var*>(n)) fold_bounds(*v, at);
    if (mBoundCut != nullptr) return s::nullopt;
  }
  s::optional<long long> value;
  s::optional<syntax_error> failed;
  bool same = true;
  for (s::size_t trial = 0; same and trial < 1UZ << (2 * args.size());
       ++trial) {
    mTriedTypes.clear();
    for (auto [n, i] : open)
      mTriedTypes.emplace(
          n, tried_type(n, i ? SIZES[trial >> (2 * *i) & 3] : 0));
    if (not s::ranges::all_of(nodes, [&](const ASTNode* n) {
          return same_kinds(n);
        }))
      continue;
    try {
      s::optional<long long> n = const_int(node, at);
      same = n and (not value or *n == *value);
      value = n;
    } catch (const syntax_error& e) {
      failed = e;
    }
  }
  mTriedTypes.clear();
  if (not same) return s::nullopt;
  if (not value and failed) throw *failed;
  if (value) mAnyKind = true;
  return value;
}

// Folds the bounds of the array var, if it is one, into mBounds.
void Parser::fold_bounds(const Var& var, const Token& at) const {
  auto sym = mSymbols->find(var.name);
  if (not sym or not sym->get().is_array()) return;
  for (const ASTNode* dim : *sym->get().dims)
    if (auto* bound = dynamic_cast<const Bound*>(dim))
      for (const ASTNode* part : {bound->lower, bound->upper})
        if (mBoundCut == nullptr) bound_value(part, at);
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
    return literal_value(*lit);
  }
  if (auto known = folded(node)) return known->get().real();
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
  if (auto* c = dynamic_cast<const Call*>(node)) {
    if (c->known != nullptr and (c->known->type.type == TY::REAL or
                                 c->known->type.type == TY::DOUBLE))
      return c->known->re;
    if (c->rtype.type == TY::REAL or c->rtype.type == TY::DOUBLE)
      return fold_real_intrinsic(*c, at);
    if (c->rtype.type != TY::INTEGER) return s::nullopt;
    s::optional<long long> n = const_int(node, at);
    return n ? s::optional(static_cast<double>(*n)) : s::nullopt;
  }
  auto* b = dynamic_cast<const BinaryOp*>(node);
  if (b == nullptr) {
    if (not node->is_param_element()) return s::nullopt;
    auto* element = static_cast<const Indexing*>(node);
    if (not real_or_integer(element->rtype.type)) return s::nullopt;
    auto value = param_element(*element, at);
    if (not value) return s::nullopt;
    return value->type.type == TY::INTEGER
        ? static_cast<double>(value->integer) : value->re;
  }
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

// REAL intrinsics of constant REAL or INTEGER arguments: conversions, ABS,
// MOD, SIGN, DIM, MAX, MIN, AINT, ANINT and the elementary functions
// (fold_real), computed in double precision and rounded to the result's
// kind. MPFR, which gfortran uses, may differ in the last bit of an
// elementary function; a zero (SIN(0.0), LOG(1.0)) is exact either way.
s::optional<double> Parser::fold_real_intrinsic(
    const Call& call,
    const Token& at) const
{
  auto intrinsic = any_intrinsic_of(call.name, resolve(call.name));
  if (not intrinsic or call.arguments.empty()) return s::nullopt;
  // a KIND argument already sized rtype (REAL(1, 8) is DOUBLE PRECISION,
  // REAL(1D39, 4) overflows REAL): fold the arguments before it
  s::size_t kind = intrinsic->get().kind_index;
  s::size_t count = call.arguments.size();
  if (kind != 0) count = s::min(kind, count);
  s::vector<double> x;
  if (not intrinsic->get().model and not is_boz(call.arguments[0])) {
    for (s::size_t k = 0; k < count; ++k) {
      s::optional<double> v = const_real(call.arguments[k], at);
      if (not v) return s::nullopt;
      x.push_back(*v);
    }
  }
  return real_intrinsic_value(call, x, at);
}

// The reference call with the values x of its arguments; none for a BOZ
// constant or an inquiry (HUGE(X)).
s::optional<double> Parser::real_intrinsic_value(
    const Call& call,
    s::span<const double> x,
    const Token& at) const
{
  s::string name = SymbolTable::key(call.name);
  if (x.empty()) {
    const ASTNode* arg = call.arguments[0];
    if (not is_boz(arg)) return model_value(name, node_type(arg));
    // REAL(Z'3F800000') and DBLE(Z'...') take the constant's bits
    unsigned long long bits = boz_bits(static_cast<const Lit*>(arg)->value);
    if (call.arguments.size() != 1) return s::nullopt;
    if (name == "REAL")
      return s::bit_cast<float>(static_cast<s::uint32_t>(bits));
    if (name == "DBLE") return s::bit_cast<double>(bits);
    return s::nullopt;
  }
  if (x.size() == 2 and x[1] == 0 and
      (name == "MOD" or name == "AMOD" or name == "DMOD"))
    error(at, "MOD argument P must not be zero");
  if (const char* why = domain_error(name, x))
    error(at, (x.size() == 1 ? "argument of " : "arguments of ") + name +
          " " + why);
  s::optional<double> out = fold_real(name, x);
  if (not out) return s::nullopt;
  out = rounded(*out, call.rtype, x);
  // gfortran: "Arithmetic overflow converting REAL(8) to REAL(4)" for
  // REAL(1.0D300), SNGL(1.0D300), "Result of EXP overflows its kind"
  if (out and s::isinf(*out)) real_overflow(at, call.rtype);
  return out;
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
  // an INTEGER operand is converted first: 16777217 + 0.5 is 16777216.5;
  // an INTEGER exponent is not
  if (op.rtype.size == 4) {
    l = to_float(*l);
    if (op.op != BOP::POW) r = to_float(*r);
  }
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
  if (auto* lit = dynamic_cast<const Lit*>(node)) {
    s::size_t comma = lit->value.find(',');
    return rounded_parts(real_text(lit->value.substr(0, comma)),
                         real_text(lit->value.substr(comma + 1)), type);
  }
  if (auto known = folded(node)) return known->get().z;
  if (node->is_param_element()) {
    auto value = param_element(static_cast<const Indexing&>(*node), at);
    return value ? Value(s::complex(value->re, value->im)) : s::nullopt;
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
    if (c->known != nullptr) return s::complex(c->known->re, c->known->im);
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
    Value out = rounded_parts(re->real(), *im, type);
    // gfortran: "Result of CMPLX overflows its kind"
    if (out and ((s::isfinite(re->real()) and s::isinf(out->real())) or
                 (s::isfinite(*im) and s::isinf(out->imag()))))
      real_overflow(at, real_of_size(type.size / 2));
    return out;
  }
  auto* b = dynamic_cast<const BinaryOp*>(node);
  if (b == nullptr or not folds_complex(*b)) return s::nullopt;
  return fold_left_chain(
      node, folds_complex,
      [&](const ASTNode* n) { return const_complex(n, at); },
      [&](const BinaryOp& op, Value l) {
        return complex_operation(op, l, const_complex(op.right, at));
      });
}

// op applied to the values l and r of its operands; nullopt when either is
// not known or op is not folded.
s::optional<s::complex<double>> Parser::complex_operation(
    const BinaryOp& op,
    s::optional<s::complex<double>> l,
    s::optional<s::complex<double>> r) const
{
  if (not l or not r or not folds_complex(op)) return s::nullopt;
  // an INTEGER or REAL operand is converted first
  l = rounded_parts(l->real(), l->imag(), op.rtype);
  r = rounded_parts(r->real(), r->imag(), op.rtype);
  if (not l or not r) return s::nullopt;
  s::complex<double> out = op.op == BOP::ADD ? *l + *r
                         : op.op == BOP::SUB ? *l - *r : *l * *r;
  return rounded_parts(out.real(), out.imag(), op.rtype);
}

// Folds the constant parts of an expression, reporting what gfortran does:
// a quotient of constants with a zero divisor (Y/0.0 is accepted), constant
// powers (0.0**(-1), (-1.0)**0.5) and intrinsic references (MOD(1, 0),
// SQRT(-1.0)). With strict, an operation on the value of an intrinsic
// reference must stay in its kind's range: gfortran folds those later than
// literals and PARAMETERs, with a range check ("Arithmetic overflow" for
// INT(5) + 2147483647, not for 2147483647 + 1), except in a PARAMETER value.
// Operands are folded before the node they belong to: every node is folded
// once, and nothing recurses. A reference and a substring fold through
// const_int, const_real or const_complex, which find the values of the nodes
// below in mFolded; an operation takes them from its operands directly.
void Parser::check_constants(
    const ASTNode* root,
    const Token& at,
    bool strict) const
{
  mFoldValues.clear();
  mFoldTasks.clear();
  auto push = [&](const ASTNode* node) {
    mFoldTasks.push_back(FoldTask{node, 0, false, false});
  };
  auto open = [&](const ASTNode* node, s::size_t count, bool reads) {
    mFoldTasks.push_back(FoldTask{node, count, true, reads});
  };
  auto push_all = [&](const s::vector<ASTNode*>& nodes) {
    for (s::size_t i = nodes.size(); i-- > 0;) push(nodes[i]);
  };
  int readers = 0;  // open tasks that read mFolded
  push(root);
  while (not mFoldTasks.empty()) {
    FoldTask task = mFoldTasks.back();
    mFoldTasks.pop_back();
    if (not task.ready) {
      // most nodes are leaves: spare them the other casts
      if (task.node == nullptr or is_leaf(task.node)) {
        mFoldValues.push_back(fold_leaf(task.node, at));
      } else if (auto* b = dynamic_cast<const BinaryOp*>(task.node)) {
        open(b, 2, false);
        push(b->right);
        push(b->left);
      } else if (auto* u = dynamic_cast<const UnaryOp*>(task.node)) {
        open(u, 1, false);
        push(u->expr);
      } else if (auto* c = dynamic_cast<const Call*>(task.node);
                 c != nullptr and c->known != nullptr) {
        mFoldValues.push_back(fold_leaf(c, at));
        mFoldValues.back().called = true;
      } else if (c != nullptr) {
        open(c, c->arguments.size(), true);
        push_all(c->arguments);
        ++readers;
      } else if (auto* e = dynamic_cast<const Indexing*>(task.node)) {
        open(e, e->indexes->indexes.size(), false);
        push_all(e->indexes->indexes);
      } else if (auto* t = dynamic_cast<const Triplet*>(task.node)) {
        open(t, 3, false);
        for (const ASTNode* part : {t->step, t->last, t->first})
          push(part);
      } else if (auto* sub = dynamic_cast<const Substring*>(task.node)) {
        open(sub, 3, true);
        for (const ASTNode* part : {sub->last, sub->first, sub->target})
          push(part);
        ++readers;
      } else {
        // of an array constructor
        s::vector<const ASTNode*> parts = operands(task.node);
        open(task.node, parts.size(), false);
        for (s::size_t i = parts.size(); i-- > 0;) push(parts[i]);
      }
      continue;
    }
    s::size_t first = mFoldValues.size() - task.operands;
    Folded value = fold_node(
        task.node, s::span<const Folded>(mFoldValues).subspan(first), at,
        strict);
    mFoldValues.resize(first);
    if (task.reads) --readers;
    if (readers != 0 and value.constant and task.operands != 0 and
        node_type(task.node).type != TY::UNKNOWN)
      mFolded.emplace(task.node, value);
    mFoldValues.push_back(value);
  }
  // clear() visits every bucket: a huge expression must not slow the others
  // (assigning {} keeps the buckets)
  if (mFolded.bucket_count() > MAX_FOLDED_BUCKETS)
    mFolded = umap<const ASTNode*, Folded>();
  else mFolded.clear();
}

// check_constants of a node whose operands are folded to parts.
Parser::Folded Parser::fold_node(
    const ASTNode* node,
    s::span<const Folded> parts,
    const Token& at,
    bool strict) const
{
  if (auto* b = dynamic_cast<const BinaryOp*>(node))
    return check_operation(*b, parts[0], parts[1], at, strict);
  Folded out;
  if (auto* u = dynamic_cast<const UnaryOp*>(node)) {
    out = parts[0];
    if (u->op != UOP::NEG) return out;
    if (out.n) out.n = *out.n == INT64_MIN ? s::nullopt : s::optional(-*out.n);
    if (out.x) out.x = -*out.x;
    if (out.z) out.z = -*out.z;
    return out;
  }
  out.constant = s::ranges::all_of(parts, &Folded::constant);
  if (auto* c = dynamic_cast<const Call*>(node)) {
    auto intrinsic = any_intrinsic_of(c->name, resolve(c->name));
    out.constant = intrinsic and
                   ((intrinsic->get().constant and out.constant) or
                    constant_inquiry(*c, *intrinsic));
    out.called = true;
  } else if (dynamic_cast<const Substring*>(node) == nullptr) {
    // subscripts of a section are Triplets, which are not constant
    out.constant = out.constant and node->is_param_element();
  }
  if (out.constant) set_value(out, node, at);
  return out;
}

// A constant, a variable's name or, for nullptr, an omitted argument or
// substring bound.
Parser::Folded Parser::fold_leaf(const ASTNode* node, const Token& at) const {
  Folded out;
  out.constant = node == nullptr or non_constant(node) == nullptr;
  if (node != nullptr and out.constant) set_value(out, node, at);
  return out;
}

// Folds the constant node into out.
void Parser::set_value(
    Folded& out,
    const ASTNode* node,
    const Token& at) const
{
  FunType type = node_type(node);
  if (type.type == TY::INTEGER) out.n = const_int(node, at);
  else if (type.type == TY::COMPLEX) out.z = const_complex(node, at);
  else out.x = const_real(node, at);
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
  const s::complex<double> zero;
  if (op.op == BOP::DIV and ((divisor and *divisor == 0) or r.z == zero))
    error(at, "division by zero in a constant expression");
  // gfortran: "Arithmetic overflow" for (0.0,0.0)**(-1)
  if (op.op == BOP::POW and divisor and *divisor < 0 and l.z == zero)
    error(at, "division by zero in a constant expression");
  strict = strict and out.called;
  if (op.rtype.type == TY::INTEGER) {
    out.n = int_operation(op, l.n, r.n, at);
    if (strict and out.n and not fits_integer_kind(*out.n, op.rtype.size))
      int_overflow(at, op.rtype.size);
  } else if (op.rtype.type == TY::REAL or op.rtype.type == TY::DOUBLE) {
    out.x = real_operation(op, l.real(), r.real(), at);
    if (strict and out.x and s::isinf(*out.x)) real_overflow(at, op.rtype);
  } else {
    out.z = complex_operation(op, l.complex(), r.complex());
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

// Whether a reference to intrinsic is constant although its arguments need
// not be.
bool Parser::constant_inquiry(
    const Call& call,
    const IntrinsicInfo& intrinsic) const
{
  return intrinsic.model or inquiry(call, intrinsic).has_value();
}

// The value of an inquiry function's reference that depends only on its
// argument's type and constant array bounds, not on its value (gfortran:
// LEN(C) of a fixed-length C, KIND(X), SIZE(A), UBOUND(A, 1)); nullopt for
// any other reference, an unknown type, length or bound.
s::optional<long long> Parser::inquiry(
    const Call& call,
    const IntrinsicInfo& intrinsic) const
{
  if (not intrinsic.inquiry or call.arguments.empty()) return s::nullopt;
  const ASTNode* dim = call.arguments.size() > 1 ? call.arguments[1] : nullptr;
  if (intrinsic.array and dim != nullptr) {
    s::optional<long long> k = const_int(dim, peek());
    return k ? dimension_inquiry(call, *k) : s::nullopt;
  }
  return type_inquiry(call, intrinsic);
}

// An inquiry about call's argument as a whole.
s::optional<long long> Parser::type_inquiry(
    const Call& call,
    const IntrinsicInfo& intrinsic) const
{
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
  if (intrinsic.model) return model_number(name, type);
  bool bytes = name == "SIZEOF" or name == "STORAGE_SIZE";
  auto* v = dynamic_cast<const Var*>(arg);
  if (v == nullptr) return s::nullopt;
  auto sym = mSymbols->find(v->name);
  bool array = sym and sym->get().is_array();
  if (name == "RANK")
    return array ? static_cast<long long>(sym->get().dims->size()) : 0;
  if (bytes) {
    if (type.type == TY::UNKNOWN or type.varlen) return s::nullopt;
    // wraps past 64 bits, as in gfortran
    if (name == "STORAGE_SIZE") return static_cast<long long>(8 * type.size);
    auto size = static_cast<long long>(type.size);
    s::optional<long long> n = array ? array_size(sym->get(), peek()) : 1;
    if (not n or __builtin_mul_overflow(size, *n, &size)) return s::nullopt;
    return size;
  }
  return array and name == "SIZE" ? array_size(sym->get(), peek())
                                  : s::nullopt;
}

// SIZE, LBOUND or UBOUND of dimension k (from 1) of the array call names.
s::optional<long long> Parser::dimension_inquiry(
    const Call& call,
    long long k) const
{
  auto* v = dynamic_cast<const Var*>(call.arguments[0]);
  auto sym = v != nullptr ? mSymbols->find(v->name) : s::nullopt;
  if (not sym or not sym->get().is_array()) return s::nullopt;
  const s::vector<ASTNode*>& dims = *sym->get().dims;
  if (k < 1 or k > static_cast<long long>(dims.size())) return s::nullopt;
  s::string name = SymbolTable::key(call.name);
  auto* bound = static_cast<const Bound*>(dims[static_cast<s::size_t>(k - 1)]);
  s::optional<long long> lo = bound_value(bound->lower, peek());
  if (not lo) return s::nullopt;
  // that of an empty dimension as well
  if (*lo == 1 and name == "LBOUND") return 1;
  s::optional<long long> hi = bound_value(bound->upper, peek());
  if (not hi) return s::nullopt;
  // an empty dimension has bounds 1 and 0
  if (*hi < *lo) return name == "LBOUND" ? 1 : 0;
  return name == "LBOUND" ? lo : name == "UBOUND" ? hi : extent(*lo, *hi);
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
  FunType type = kind_type(&call);
  s::size_t kind = integer_kind(type);
  auto intrinsic = any_intrinsic_of(call.name, resolve(call.name));
  if (not intrinsic) return s::nullopt;
  if (s::optional<long long> value = inquiry(call, *intrinsic)) {
    // gfortran: "Result of LEN overflows its kind"
    if (not fits_integer_kind(*value, kind)) int_overflow(at, kind);
    return value;
  }
  const s::vector<ASTNode*>& args = call.arguments;
  if (args.empty()) return s::nullopt;
  FunType first = node_type(args[0]);
  if (first.type == TY::CHARACTER) return fold_char_inquiry(call);
  if (is_int_conversion(call.name)) {
    // the result kind, from a KIND argument (call_type): INT(Z'FFFF', 2)
    // takes the low 16 bits, -1; INT(Z'100000001', 8) all 64 (ADR-041)
    if (is_boz(args[0])) {
      if (type.type == TY::UNKNOWN) return s::nullopt;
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
    s::optional<long long> v = truncated(whole_part(call.name, *r), kind);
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
  return int_intrinsic_value(call, values, at);
}

// The references to INTEGER intrinsics of constant strings: LEN, ICHAR and
// the string searches.
s::optional<long long> Parser::fold_char_inquiry(const Call& call) const {
  const s::vector<ASTNode*>& args = call.arguments;
  s::optional<s::string> text = const_chars(args[0]);
  if (not text) return s::nullopt;
  s::string name = SymbolTable::key(call.name);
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

// The reference call to an INTEGER intrinsic with the values of its INTEGER
// arguments.
s::optional<long long> Parser::int_intrinsic_value(
    const Call& call,
    s::span<const long long> values,
    const Token& at) const
{
  s::string name = SymbolTable::key(call.name);
  s::size_t kind = integer_kind(kind_type(&call));
  long long a = values[0];
  long long b = values.size() > 1 ? values[1] : 0;
  if (name == "MAX" or name == "MAX0")
    return *s::max_element(values.begin(), values.end());
  if (name == "MIN" or name == "MIN0")
    return *s::min_element(values.begin(), values.end());
  if (name.starts_with("SELECTED")) return selected_kind(name, values);
  // the low bytes; not those of a longer type, which gfortran leaves
  // undefined, nor with SIZE, which makes an array
  if (name == "TRANSFER") {
    FunType from = kind_type(call.arguments[0]);
    FunType to = kind_type(call.arguments[1]);
    if (values.size() != 2 or from.type != TY::INTEGER or
        to.type != TY::INTEGER or to.size > from.size)
      return s::nullopt;
    return sign_extended(static_cast<unsigned long long>(a), to.size);
  }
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
  FunType type = kind_type(count ? call.arguments[0] : &call);
  s::optional<long long> value = fold_bits(name, values, integer_kind(type));
  // gfortran: "'pos' at (1) must be less than BIT_SIZE('i')", "The absolute
  // value of SHIFT at (1) must be less than or equal to BIT_SIZE('I')",
  // "... to SIZE at (2)" for ISHFTC(1, 5, 4)
  if (not value)
    for (s::string_view shift : {"IBCLR", "IBITS", "IBSET", "ISHFT", "ISHFTC",
                                 "LSHIFT", "MASKL", "MASKR", "RSHIFT",
                                 "SHIFTA", "SHIFTL", "SHIFTR"})
      if (name == shift)
        error(at, "bit position or count of " + name + " is out of range");
  // out of range for the largest kind is so for all; the value may differ
  if (type.type == TY::UNKNOWN) return s::nullopt;
  return value;
}

// Value of an array bound, 1 for an omitted lower one; nullopt when it is
// not constant or not known yet. An expression is folded once and its result
// kept, known or not: in DIMENSION B(SIZE(A)), C(SIZE(B)), ... each bound
// would fold all those before it. forget_bounds drops what a later statement
// changes.
s::optional<long long> Parser::bound_value(
    const ASTNode* bound,
    const Token& at) const
{
  if (bound == nullptr) return 1;
  // a name alone is used as a scalar for good: no array or PARAMETER later
  if (is_leaf(bound)) return const_int(bound, at);
  // kind_free_int folded it already, or found it to be a cycle
  if (not mTriedTypes.empty()) {
    auto it = mBounds.bounds.find(bound);
    return it == mBounds.bounds.end() ? s::nullopt : it->second.value;
  }
  BoundInfo& info = mBounds.bounds[bound];
  if (mBoundUser != nullptr) info.users.push_back(mBoundUser);
  if (info.folded) return info.value;
  if (mBoundUser == nullptr) return fold_bound_chain(bound, at);
  return fold_bound(bound, at);
}

// Folds a bound that names an array dimensioned after its use (gfortran
// accepts DIMENSION B(SIZE(A)), A(3)) through MAX_BOUND_CHAIN levels of
// other bounds; the bound past them is folded on its own and the first one
// again. A bound that needs itself (A(SIZE(B)), B(SIZE(A))) has no value.
s::optional<long long> Parser::fold_bound_chain(
    const ASTNode* bound,
    const Token& at) const
{
  s::vector<const ASTNode*> open{bound};
  uset<const ASTNode*> cuts;
  while (true) {
    const ASTNode* next = open.back();
    mBoundCut = nullptr;
    s::optional<long long> value = fold_bound(next, at);
    if (not value and mBoundCut != nullptr) {
      if (cuts.insert(mBoundCut).second) {
        open.push_back(mBoundCut);
        continue;
      }
      keep_bound(next, value);  // a cycle
    }
    open.pop_back();
    if (not open.empty()) continue;
    mBoundCut = nullptr;
    return value;
  }
}

// Folds the expression bound within the bounds that use it, if any. Past
// MAX_BOUND_CHAIN levels it is left to fold_bound_chain, in mBoundCut.
s::optional<long long> Parser::fold_bound(
    const ASTNode* bound,
    const Token& at) const
{
  // the bounds that use this one are folded again: a second reference to it
  // in each of them would double the time
  if (mBoundCut != nullptr) return s::nullopt;
  int levels = scan_bound(bound);
  if (mBoundUser != nullptr and mBoundChain + levels > MAX_BOUND_CHAIN) {
    mBoundCut = bound;
    return s::nullopt;
  }
  const ASTNode* user = s::exchange(mBoundUser, bound);
  mBoundChain += levels;
  not_constant(bound, at);
  s::optional<long long> value;
  if (mBoundCut == nullptr) value = const_int(bound, at);
  if (not value) value = kind_free_int(bound, at);
  mBoundChain -= levels;
  mBoundUser = user;
  if (value or mBoundCut == nullptr) keep_bound(bound, value);
  return value;
}

// Keeps what a bound folded to; that it is unknown only to the end of the
// statement function being parsed if a dummy argument of that hides an
// intrinsic, which the bound may reference.
void Parser::keep_bound(
    const ASTNode* bound,
    s::optional<long long> value) const
{
  if (not value and s::ranges::any_of(mStmtArgs, [](s::string_view arg) {
        return find_intrinsic(arg) or find_gnu_intrinsic(arg);
      }))
    mBounds.hidden.push_back(bound);
  BoundInfo& info = mBounds.bounds[bound];
  info.value = value;
  info.folded = true;
}

// At the end of a statement function: see keep_bound.
void Parser::forget_hidden_bounds() {
  for (const ASTNode* bound : mBounds.hidden)
    mBounds.bounds[bound].folded = false;
  mBounds.hidden.clear();
}

// Notes that the value of bound depends on the names in it which are neither
// arrays nor PARAMETERs yet: a later DIMENSION X(8) changes SIZEOF(X).
// Returns the levels of recursion const_int needs for bound, which loops
// along left operands (fold_left_chain).
int Parser::scan_bound(const ASTNode* bound) const {
  // the compiler that finds such a value needs a part of the stack
  int deepest = 0;
  int extra = uses_arrays(*bound) ? VALUE_LEVELS : 0;
  s::vector<s::pair<const ASTNode*, int>> todo{{bound, 1}};
  while (not todo.empty()) {
    auto [n, level] = todo.back();
    todo.pop_back();
    deepest = s::max(deepest, level);
    if (auto* v = dynamic_cast<const Var*>(n)) {
      auto sym = mSymbols->find(v->name);
      if (not sym or not (sym->get().is_array() or sym->get().is_param()))
        mBounds.names[SymbolTable::key(v->name)].push_back(bound);
      continue;
    }
    auto* b = dynamic_cast<const BinaryOp*>(n);
    s::vector<const ASTNode*> parts = operands(n);
    // the value of one that is known depends on names, too
    if (auto* c = dynamic_cast<const Call*>(n); c != nullptr)
      parts.assign(c->arguments.begin(), c->arguments.end());
    for (const ASTNode* part : parts)
      if (part != nullptr)
        todo.emplace_back(
            part, b != nullptr and part == b->left ? level : level + 1);
  }
  return deepest + extra;
}

// name became an array or a PARAMETER: drops what is kept of the bounds that
// use it, directly or through the bounds of other arrays, and the values found
// in them.
void Parser::forget_bounds(s::string_view name) {
  auto named = mBounds.names.extract(SymbolTable::key(name));
  if (named.empty()) return;
  s::vector<const ASTNode*> todo = s::move(named.mapped());
  while (not todo.empty()) {
    auto it = mBounds.bounds.find(todo.back());
    todo.pop_back();
    if (it == mBounds.bounds.end()) continue;
    forget_values(it->first);
    const s::vector<const ASTNode*>& users = it->second.users;
    todo.insert(todo.end(), users.begin(), users.end());
    mBounds.bounds.erase(it);
  }
}

void Parser::forget_values(const ASTNode* bound) {
  s::vector<const ASTNode*> todo{bound};
  while (not todo.empty()) {
    const ASTNode* node = todo.back();
    todo.pop_back();
    if (auto* c = dynamic_cast<const Call*>(node)) c->known.reset();
    for (const ASTNode* part : operands(node))
      if (part != nullptr) todo.push_back(part);
  }
}

// Element count of an array with constant bounds; nullopt otherwise and past
// 64 bits.
s::optional<long long> Parser::array_size(
    const Symbol& sym,
    const Token& at) const
{
  long long n = 1;
  for (const ASTNode* dim : *sym.dims) {
    auto* bound = dynamic_cast<const Bound*>(dim);
    if (bound == nullptr) return s::nullopt;
    s::optional<long long> lo = bound_value(bound->lower, at);
    if (not lo) return s::nullopt;  // hi may fold the same unknown array
    s::optional<long long> hi = bound_value(bound->upper, at);
    if (not hi) return s::nullopt;
    s::optional<long long> size = extent(*lo, *hi);
    if (not size or __builtin_mul_overflow(n, *size, &n)) return s::nullopt;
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
      if (const ASTNode* bad = not_constant(limit, at, active))
        error(at, "implied DO limit: " + non_constant_reason(bad));
    ConstEnv inner = active;
    inner.emplace_back(dynamic_cast<const Var*>(loop->variable)->name,
                       s::nullopt);
    for (const ASTNode* sub : loop->items)
      check_data_item(sub, inner, at);
    return;
  }
  const ASTNode* base = item;
  if (auto* sub = dynamic_cast<const Substring*>(base)) base = sub->target;
  auto* element = dynamic_cast<const Indexing*>(base);
  for (const ASTNode* sub : subscripts(item)) {
    const ASTNode* bad = not_constant(sub, at, active);
    if (bad == nullptr) continue;
    if (element != nullptr and element->arrays and
        s::ranges::contains(element->indexes->indexes, sub))
      if (auto values = data_vector(sub, at)) {
        DataSubscripts vector{0, 0, s::ssize(*values)};
        if (not values->empty()) {
          auto [least, most] = s::ranges::minmax(*values);
          vector.first = least;
          vector.last = most;
        }
        mDataVectors.emplace(sub, vector);
        continue;
      }
    error(at, "DATA subscript: " + non_constant_reason(bad));
  }
  if (element != nullptr) base = element->variable;
  auto* v = dynamic_cast<const Var*>(base);
  auto sym = v ? mSymbols->find(v->name) : s::nullopt;
  // gfortran: "Nonconstant array section in DATA statement"
  if (sym and sym->get().is_array())
    for (const ASTNode* dim : *sym->get().dims)
      if (auto* bound = static_cast<const Bound*>(dim);
          non_constant(bound->lower) != nullptr or
          non_constant(bound->upper) != nullptr)
        error(at, "array " + quoted(v->name) +
              " with non-constant bounds cannot appear in DATA");
}

// The values of index, a subscript of a DATA item, if it is an array whose
// elements are constant and do not depend on the implied DOs.
s::optional<s::vector<long long>> Parser::data_vector(
    const ASTNode* index,
    const Token& at) const
{
  FunType type = node_type(index);
  if (not real_or_integer(type.type))
    error(at, "a DATA subscript must be INTEGER, not " + type_text(type));
  s::optional<ConstantArray> array;
  try {
    array = constant_array(
        *index, constant_env(at, [](s::string_view) { return s::nullopt; }),
        FunType(TY::INTEGER, 8));
  } catch (const compile_error& e) {
    error(at, s::string("DATA subscript: ") + e.what());
  }
  if (not array or array->dims.empty()) return s::nullopt;
  if (array->dims.size() > 1)
    error(at, "a DATA subscript must be a scalar or an array with one "
          "dimension, not " + s::to_string(array->dims.size()));
  s::vector<long long> values;
  for (s::size_t i = 0; i < array->count; ++i)
    values.push_back(element_value(*array, i).integer);
  return values;
}

// The values of a subscript along the dimension bound of a DATA item's array:
// first, last and their number, of a vector subscript the least and the largest
// instead; nullopt if one is not known.
s::optional<Parser::DataSubscripts> Parser::data_subscripts(
    const ASTNode* index,
    const Bound& bound,
    const ConstEnv& env,
    const Token& at) const
{
  auto* triplet = dynamic_cast<const Triplet*>(index);
  if (triplet == nullptr) {
    if (not mDataVectors.empty())
      if (auto it = mDataVectors.find(index); it != mDataVectors.end())
        return it->second;
    s::optional<long long> n = const_int(index, at, env);
    if (not n) return s::nullopt;
    return DataSubscripts{*n, *n, 1};
  }
  auto value = [&](const ASTNode* given, const ASTNode* declared) {
    return given != nullptr ? const_int(given, at, env)
                            : bound_value(declared, at);
  };
  s::optional<long long> first = value(triplet->first, bound.lower);
  s::optional<long long> last = value(triplet->last, bound.upper);
  s::optional<long long> step =
      triplet->step != nullptr ? const_int(triplet->step, at, env) : 1;
  if (not first or not last or not step) return s::nullopt;
  if (*step == 0) error(at, "stride of an array section must not be zero");
  s::optional<long long> count = trip_count(*first, *last, *step);
  if (not count) return s::nullopt;
  // of no more elements than fit between first and last
  long long reached = *count == 0 ? *first : *first + (*count - 1) * *step;
  return DataSubscripts{*first, reached, *count};
}

// The number of elements a DATA item names of its array, one if it is no
// section; nullopt if that is not known.
s::optional<long long> Parser::data_count(
    const Indexing& element,
    const ConstEnv& env,
    const Token& at) const
{
  if (not has_triplet(element) and mDataVectors.empty()) return 1;
  auto sym = mSymbols->find(element.variable->name);
  if (not sym or not sym->get().is_array()) return s::nullopt;
  const s::vector<ASTNode*>& dims = *sym->get().dims;
  const s::vector<ASTNode*>& indexes = element.indexes->indexes;
  if (dims.size() != indexes.size()) return s::nullopt;
  long long all = 1;
  for (s::size_t i = 0; i < dims.size(); ++i) {
    if (not is_triplet(indexes[i]) and not mDataVectors.contains(indexes[i]))
      continue;
    auto n = data_subscripts(indexes[i], static_cast<const Bound&>(*dims[i]),
                             env, at);
    if (not n or __builtin_mul_overflow(all, n->count, &all))
      return s::nullopt;
  }
  return all;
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
  // of an empty section there is no element
  if (data_count(element, env, at) == 0) return;
  for (s::size_t i = 0; i < dims.size(); ++i) {
    auto* bound = dynamic_cast<const Bound*>(dims[i]);
    if (bound == nullptr) continue;
    s::optional<DataSubscripts> sub = data_subscripts(indexes[i], *bound, env,
                                                      at);
    if (not sub or sub->count == 0) continue;
    s::optional<long long> lo = bound_value(bound->lower, at);
    if (lo and s::min(sub->first, sub->last) < *lo)
      error(at, "DATA element of " + quoted(element.variable->name) +
            " below the array lower bound");
    if (dynamic_cast<const Star*>(bound->upper) != nullptr) continue;
    s::optional<long long> hi = bound_value(bound->upper, at);
    if (hi and s::max(sub->first, sub->last) > *hi)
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
  long long trips = trip_count(*first, *last, *step).value_or(0);
  if (trips == 0) return;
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
  if (auto* e = dynamic_cast<const Indexing*>(item)) {
    s::optional<long long> n = data_count(*e, env, at);
    return n ? single(*n, e->rtype) : s::nullopt;
  }
  if (auto* sub = dynamic_cast<const Substring*>(item)) {
    auto* e = dynamic_cast<const Indexing*>(sub->target);
    s::optional<long long> n = e != nullptr ? data_count(*e, env, at) : 1;
    return n ? single(*n, sub->rtype) : s::nullopt;
  }
  auto* loop = dynamic_cast<const ImpliedDo*>(item);
  if (loop == nullptr) return s::nullopt;
  s::optional<long long> first = const_int(loop->first, at, env);
  s::optional<long long> last = const_int(loop->last, at, env);
  s::optional<long long> step = loop->step ? const_int(loop->step, at, env)
                                           : 1;
  if (not first or not last or not step or *step == 0) return s::nullopt;
  s::optional<long long> count = trip_count(*first, *last, *step);
  if (not count) return s::nullopt;
  long long trips = *count;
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
  mDataVectors.clear();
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
