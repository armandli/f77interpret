#include <parser.h>

#include <cassert>
#include <cstdint>

#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <format.h>
#include <parser_util.h>
#include <typing.h>

namespace f77i {

namespace {

// Bit i stands for the statement whose Parser::IOK value is i.
constexpr s::uint16_t RD = 1u << 0;
constexpr s::uint16_t WR = 1u << 1;
constexpr s::uint16_t OP = 1u << 3;
constexpr s::uint16_t CL = 1u << 4;
constexpr s::uint16_t IQ = 1u << 5;
constexpr s::uint16_t POS = (1u << 6) | (1u << 7) | (1u << 8);
constexpr s::uint16_t ALL = RD | WR | OP | CL | IQ | POS;

constexpr const char* STMT_NAMES[] = {
  "READ", "WRITE", "PRINT", "OPEN", "CLOSE", "INQUIRE", "REWIND",
  "BACKSPACE", "ENDFILE",
};

// One F77 specifier: where it may appear and the type of its value (VOID
// for a statement label, UNKNOWN for UNIT and FMT, which have their own
// rules).
struct SpecInfo {
  const char* name;
  IOS kind;
  TY type;
  s::uint16_t stmts;
};

// in IOS order
constexpr SpecInfo SPECS[] = {
  {"UNIT",        IOS::UNIT,        TY::UNKNOWN,   ALL},
  {"FMT",         IOS::FMT,         TY::UNKNOWN,   RD | WR},
  {"REC",         IOS::REC,         TY::INTEGER,   RD | WR},
  {"IOSTAT",      IOS::IOSTAT,      TY::INTEGER,   ALL},
  {"ERR",         IOS::ERR,         TY::VOID,      ALL},
  {"END",         IOS::END,         TY::VOID,      RD},
  {"FILE",        IOS::FILE,        TY::CHARACTER, OP | IQ},
  {"STATUS",      IOS::STATUS,      TY::CHARACTER, OP | CL},
  {"ACCESS",      IOS::ACCESS,      TY::CHARACTER, OP | IQ},
  {"FORM",        IOS::FORM,        TY::CHARACTER, OP | IQ},
  {"RECL",        IOS::RECL,        TY::INTEGER,   OP | IQ},
  {"BLANK",       IOS::BLANK,       TY::CHARACTER, OP | IQ},
  {"EXIST",       IOS::EXIST,       TY::LOGICAL,   IQ},
  {"OPENED",      IOS::OPENED,      TY::LOGICAL,   IQ},
  {"NUMBER",      IOS::NUMBER,      TY::INTEGER,   IQ},
  {"NAMED",       IOS::NAMED,       TY::LOGICAL,   IQ},
  {"NAME",        IOS::NAME,        TY::CHARACTER, IQ},
  {"SEQUENTIAL",  IOS::SEQUENTIAL,  TY::CHARACTER, IQ},
  {"DIRECT",      IOS::DIRECT,      TY::CHARACTER, IQ},
  {"FORMATTED",   IOS::FORMATTED,   TY::CHARACTER, IQ},
  {"UNFORMATTED", IOS::UNFORMATTED, TY::CHARACTER, IQ},
  {"NEXTREC",     IOS::NEXTREC,     TY::INTEGER,   IQ},
  {"ACTION",      IOS::ACTION,      TY::CHARACTER, OP | IQ},
  {"POSITION",    IOS::POSITION,    TY::CHARACTER, OP | IQ},
};
static_assert(sizeof(SPECS) / sizeof(SPECS[0]) ==
              static_cast<s::size_t>(IOS::POSITION) + 1);

// longest constant character value folded for a format or a specifier;
// real formats are far shorter, and each use parses the value again
constexpr s::size_t MAX_CONST_CHARS = 1u << 16;
// nodes visited folding one constant: PARAMETERs that concatenate an
// earlier one twice double the work per level
constexpr int CONST_CHAR_STEPS = 100000;

const SpecInfo& info_of(IOS kind) {
  return SPECS[static_cast<int>(kind)];
}

const SpecInfo* find_spec(s::string_view name) {
  for (const SpecInfo& info : SPECS)
    if (same_name(info.name, name)) return &info;
  return nullptr;
}

// Specifiers of Fortran 90 and later that gfortran also accepts, rejected
// by decision (ADR-030); ACTION and POSITION are in SPECS.
bool later_spec(s::string_view name) {
  for (s::string_view later : {"DELIM", "PAD", "IOLENGTH", "ADVANCE",
                               "SIZE", "EOR", "NML", "READ", "WRITE",
                               "READWRITE", "NEWUNIT", "IOMSG", "ENCODING",
                               "DECIMAL", "ROUND", "SIGN", "ASYNCHRONOUS",
                               "POS", "ID", "PENDING", "STREAM", "CONVERT"})
    if (same_name(later, name)) return true;
  return false;
}

bool is_star(const ASTNode* node) {
  return dynamic_cast<const Star*>(node) != nullptr;
}

// Contents of a quoted character constant, a doubled quote read as one.
s::string unquoted(s::string_view literal) {
  s::string out;
  if (literal.size() < 2) return out;
  char quote = literal.front();
  for (s::size_t i = 1; i + 1 < literal.size(); ++i) {
    if (literal[i] == quote) ++i;
    out += literal[i];
  }
  return out;
}

void add_spec(
    IoStmt& node,
    s::unique_ptr<ASTNode> value,
    int target,
    IOS kind)
{
  node.specs.push_back(IoSpec{value.get(), target, kind});
  value.release();
}

} // namespace

// READ (cilist) [[,] iolist], READ f [, iolist], WRITE (cilist) [[,]
// iolist], PRINT f [, iolist], OPEN, CLOSE and INQUIRE (list), REWIND,
// BACKSPACE and ENDFILE u or (list). The comma after a control list is a
// gfortran -std=legacy extension.
s::unique_ptr<ASTNode> Parser::parse_io_statement() {
  const Token& start = peek();
  ++mPos;
  s::unique_ptr<IoStmt> node;
  IOK stmt = IOK::READ;
  switch (start.type) {
  case TT::READ:
    node = s::make_unique<Read>(mLabel);

  break; case TT::WRITE:
    stmt = IOK::WRITE;
    node = s::make_unique<Write>(mLabel);

  break; case TT::PRINT:
    stmt = IOK::PRINT;
    node = s::make_unique<Print>(mLabel);

  break; case TT::OPEN:
    stmt = IOK::OPEN;
    node = s::make_unique<Open>(mLabel);

  break; case TT::CLOSE:
    stmt = IOK::CLOSE;
    node = s::make_unique<Close>(mLabel);

  break; case TT::INQUIRE:
    stmt = IOK::INQUIRE;
    node = s::make_unique<Inquire>(mLabel);

  break; case TT::REWIND:
    stmt = IOK::REWIND;
    node = s::make_unique<Rewind>(mLabel);

  break; case TT::BACKSPACE:
    stmt = IOK::BACKSPACE;
    node = s::make_unique<Backspace>(mLabel);

  break; case TT::ENDFILE:
    stmt = IOK::ENDFILE;
    node = s::make_unique<Endfile>(mLabel);

  break; default:
    assert(false); // should never get here
  }
  s::string name = STMT_NAMES[static_cast<int>(stmt)];
  bool has_list = stmt == IOK::READ or stmt == IOK::WRITE or
                  stmt == IOK::PRINT;
  bool comma = false;
  if (at(TT::LPAREN) and stmt != IOK::PRINT) {
    parse_control_list(*node, stmt);
    comma = has_list and accept(TT::COMMA);
  } else if (stmt == IOK::READ or stmt == IOK::PRINT) {
    parse_format_id(*node);
    comma = accept(TT::COMMA);
    if (not comma and mPos < mEnd)
      error(peek(), "expected ',' after the format of " + name);
  } else if (stmt == IOK::REWIND or stmt == IOK::BACKSPACE or
             stmt == IOK::ENDFILE) {
    if (mPos == mEnd) error(start, name + " needs a unit");
    add_spec(*node, parse_unit(stmt), kInvalidLabel, IOS::UNIT);
  } else {
    error(peek(), name + " needs a control list in parentheses");
  }
  if (comma and mPos == mEnd)
    error(peek(), "',' without an I/O list after it in " + name);
  if (has_list and mPos < mEnd) parse_io_list(*node, stmt == IOK::READ);
  return node;
}

// label FORMAT (specification); the label is required (gfortran), and a
// FORMAT cannot end a DO loop or stand in BLOCK DATA.
s::unique_ptr<ASTNode> Parser::parse_format_stmt() {
  const Token& start = peek();
  ++mPos;
  if (mLabel == kInvalidLabel)
    error(start, "FORMAT statement without a statement label");
  if (mUnit.kind == UK::BLOCK_DATA)
    error(start, "FORMAT statement in a BLOCK DATA unit");
  check_terminal(start, "FORMAT");
  if (not at(TT::FORMAT_SPEC))
    error(peek(), "expected '(' after FORMAT");
  // one FORMAT_SPEC token per physical line
  s::string text;
  while (at(TT::FORMAT_SPEC))
    text += tok(mPos++).value;
  auto items = parse_format(text, FormatSource::STATEMENT);
  if (not items) error(start, items.error());
  return s::make_unique<Format>(s::move(text), s::move(*items), mLabel);
}

// ( spec {, spec} ): a positional UNIT first, then (READ and WRITE) a
// positional FMT, then NAME = value specifiers, each at most once.
void Parser::parse_control_list(IoStmt& node, IOK stmt) {
  const Token& open = peek();
  s::string name = STMT_NAMES[static_cast<int>(stmt)];
  expect(TT::LPAREN, "'('");
  s::size_t positional = 0;
  bool named = false;
  do {
    const Token& t = peek();
    if (mPos < mEnd and is_name(t.type) and
        tok(mPos + 1).type == TT::EQUALS) {
      named = true;
      const SpecInfo* info = find_spec(t.value);
      if (info == nullptr and later_spec(t.value))
        error(t, "specifier " + quoted(t.value) + " (Fortran 90 or later) "
              "is not supported in " + name);
      if (info == nullptr)
        error(t, "unknown specifier " + quoted(t.value) + " in " + name);
      if ((info->stmts & (1u << static_cast<int>(stmt))) == 0)
        error(t, s::string(info->name) + "= is not allowed in " + name);
      mPos += 2;
      parse_spec(node, stmt, info->kind, t);
      continue;
    }
    if (at(TT::RPAREN)) unexpected(t);
    if (named)
      error(t, "positional specifier after a NAME= specifier in " + name);
    if (positional == 0) {
      parse_spec(node, stmt, IOS::UNIT, t);
    } else if (positional == 1 and
               (stmt == IOK::READ or stmt == IOK::WRITE)) {
      parse_spec(node, stmt, IOS::FMT, t);
    } else {
      error(t, "too many positional specifiers in " + name);
    }
    ++positional;
  } while (accept(TT::COMMA));
  expect(TT::RPAREN, "')'");
  check_control_list(node, stmt, open);
}

// The value of one specifier. IOSTAT= and INQUIRE's results (everything
// but UNIT=, FILE= and ERR=) are variables the statement defines.
void Parser::parse_spec(IoStmt& node, IOK stmt, IOS kind, const Token& at) {
  const SpecInfo& info = info_of(kind);
  if (node.spec(kind) != nullptr)
    error(at, "duplicate " + s::string(info.name) + "= specifier");
  if (kind == IOS::UNIT) {
    add_spec(node, parse_unit(stmt), kInvalidLabel, kind);
    return;
  }
  if (kind == IOS::FMT) {
    parse_format_id(node);
    return;
  }
  if (info.type == TY::VOID) {
    LR ref = kind == IOS::END ? LR::END : LR::ERR;
    add_spec(node, nullptr, parse_label_ref(ref), kind);
    return;
  }
  const Token& start = peek();
  Expr value = parse_expr();
  s::string what = s::string(info.name) + "=";
  bool output = stmt == IOK::INQUIRE ? kind != IOS::FILE
                                     : kind == IOS::IOSTAT;
  if (output) {
    check_variable(value.node.get(), start, what, true);
  } else if (auto* v = dynamic_cast<const Var*>(value.node.get());
             v != nullptr and resolve(v->name).is_array) {
    error(start, what + " must be scalar, not the array " + quoted(v->name));
  }
  check_no_section(value.node.get(), start, what);
  TY type = value.type.type;
  // gfortran types a Hollerith constant as one of no type
  bool hollerith =
      info.type == TY::CHARACTER and is_hollerith(value.node.get());
  if ((type != info.type and type != TY::UNKNOWN) or hollerith)
    error(start, what + " must be " + type_keyword(info.type) + ", not " +
          (hollerith ? s::string("a Hollerith constant")
                     : type_text(value.type)));
  add_spec(node, s::move(value.node), kInvalidLabel, kind);
}

// A unit: an INTEGER expression; in READ and WRITE also * or an internal
// file (a CHARACTER variable, array element, substring or array, not a
// constant: gfortran).
s::unique_ptr<ASTNode> Parser::parse_unit(IOK stmt) {
  const Token& t = peek();
  bool rw = stmt == IOK::READ or stmt == IOK::WRITE;
  if (rw and accept(TT::STAR)) return s::make_unique<Star>();
  Expr unit = parse_expr();
  TY type = unit.type.type;
  if (type == TY::INTEGER or type == TY::UNKNOWN) {
    check_no_section(unit.node.get(), t, "UNIT");
    return s::move(unit.node);
  }
  if (type == TY::CHARACTER and rw) {
    const ASTNode* root = unit.node.get();
    if (auto* sub = dynamic_cast<const Substring*>(root)) root = sub->target;
    auto* v = dynamic_cast<const Var*>(root);
    auto* element = dynamic_cast<const Indexing*>(root);
    if (element != nullptr ? element->constant
                           : v == nullptr or resolve(v->name).param)
      error(t, "an internal file must be a CHARACTER variable, array "
            "element, substring or array");
    return s::move(unit.node);
  }
  error(t, "UNIT must be an INTEGER expression" +
        s::string(rw ? " or a CHARACTER variable" : "") + ", not " +
        type_text(unit.type));
}

// A format: a FORMAT label, * (list-directed), a CHARACTER expression
// (parsed now when it is constant), an array of any type or an array
// element (formats stored by DATA, gfortran), or a scalar INTEGER variable
// that an ASSIGN gives a FORMAT label (checked at END). A section must be
// CHARACTER.
void Parser::parse_format_id(IoStmt& node) {
  const Token& t = peek();
  if (accept(TT::STAR)) {
    add_spec(node, s::make_unique<Star>(), kInvalidLabel, IOS::FMT);
    return;
  }
  TT next = tok(mPos + 1).type;
  bool alone = mPos + 1 >= mEnd or next == TT::COMMA or next == TT::RPAREN;
  if (at(TT::INT_LITERAL) and alone) {
    add_spec(node, nullptr, parse_label_ref(LR::FMT), IOS::FMT);
    return;
  }
  if (at(TT::HOLLERITH) and alone)
    error(t, "a Hollerith constant cannot be a format");
  Expr fmt = parse_expr();
  const ASTNode* value = fmt.node.get();
  TY type = fmt.type.type;
  bool ok = type == TY::CHARACTER or type == TY::UNKNOWN or
            (dynamic_cast<const Indexing*>(value) != nullptr and
             not is_section(value));
  if (auto* v = dynamic_cast<const Var*>(value);
      v != nullptr and type != TY::CHARACTER) {
    NameInfo info = resolve(v->name);
    ok = info.is_array or
         ((type == TY::INTEGER or type == TY::UNKNOWN) and not info.param);
    if (ok and not info.is_array)
      mUnit.deferred.push_back(Deferred{&t, v->name, DK::ASSIGNED_FORMAT});
  }
  if (not ok)
    error(t, "a format must be a statement label, '*', a CHARACTER "
          "expression, an array or an INTEGER variable assigned a FORMAT "
          "label, not " + type_text(fmt.type));
  if (type == TY::CHARACTER) {
    if (s::optional<s::string> text = const_chars(value)) {
      auto items = parse_format(*text, FormatSource::CONSTANT);
      if (not items) error(t, items.error());
      auto parsed = s::make_unique<Format>(s::move(*text), s::move(*items));
      node.format = parsed.release();
    }
  }
  add_spec(node, s::move(fmt.node), kInvalidLabel, IOS::FMT);
}

// Rules gfortran checks on a whole control list.
void Parser::check_control_list(
    const IoStmt& node,
    IOK stmt,
    const Token& at)
{
  s::string name = STMT_NAMES[static_cast<int>(stmt)];
  const IoSpec* unit = node.spec(IOS::UNIT);
  if (stmt == IOK::INQUIRE) {
    bool file = node.spec(IOS::FILE) != nullptr;
    if (unit != nullptr and file)
      error(at, "INQUIRE cannot have both FILE= and UNIT=");
    if (unit == nullptr and not file)
      error(at, "INQUIRE needs FILE= or UNIT=");
    return;
  }
  if (unit == nullptr) error(at, name + " needs a UNIT= specifier");
  if (stmt == IOK::OPEN or stmt == IOK::CLOSE) {
    check_open_close(node, stmt, at);
    return;
  }
  if (stmt != IOK::READ and stmt != IOK::WRITE) return;
  const IoSpec* fmt = node.spec(IOS::FMT);
  bool rec = node.spec(IOS::REC) != nullptr;
  bool internal = node_type(unit->value).type == TY::CHARACTER;
  if (rec and fmt != nullptr and is_star(fmt->value))
    error(at, "REC= is not allowed with list-directed FMT=*");
  if (rec and node.spec(IOS::END) != nullptr)
    error(at, "END= is not allowed with REC=");
  if (rec and internal) error(at, "REC= is not allowed with an internal file");
  if (fmt == nullptr and internal)
    error(at, "an internal file needs a format");
  if (fmt == nullptr and is_star(unit->value))
    error(at, "UNIT=* needs a format");
}

// Constant STATUS=, ACCESS=, FORM=, BLANK=, ACTION= and POSITION= values
// must be ones gfortran knows (any case, trailing blanks ignored), with the
// legacy STATUS='REPLACE' and ACCESS='APPEND' (VAX, g77: sequential,
// positioned at the end); ACCESS='STREAM' is rejected by decision
// (ADR-030). gfortran also rejects SCRATCH with FILE=, NEW or REPLACE
// without FILE=, BLANK= for an unformatted file, RECL= below 1 and
// POSITION= with direct access; ACCESS='APPEND' with another POSITION= is
// its run-time error.
void Parser::check_open_close(
    const IoStmt& node,
    IOK stmt,
    const Token& at)
{
  s::string name = STMT_NAMES[static_cast<int>(stmt)];
  auto choice = [&](IOS kind, s::initializer_list<s::string_view> values) {
    s::optional<s::string> text = spec_text(node, kind);
    if (not text) return s::string();
    s::string allowed;
    for (s::string_view v : values) {
      if (*text == v) return *text;
      allowed += (allowed.empty() ? "" : ", ") + s::string(v);
    }
    error(at, s::string(info_of(kind).name) + "= value " + quoted(*text) +
          " in " + name + " is not one of " + allowed);
  };
  if (stmt == IOK::CLOSE) {
    choice(IOS::STATUS, {"KEEP", "DELETE"});
    return;
  }
  s::string status =
      choice(IOS::STATUS, {"OLD", "NEW", "SCRATCH", "REPLACE", "UNKNOWN"});
  if (spec_text(node, IOS::ACCESS) == "STREAM")
    error(at, "ACCESS='STREAM' (Fortran 2003) is not supported in OPEN");
  s::string access = choice(IOS::ACCESS, {"SEQUENTIAL", "DIRECT", "APPEND"});
  s::string form = choice(IOS::FORM, {"FORMATTED", "UNFORMATTED"});
  s::string blank = choice(IOS::BLANK, {"NULL", "ZERO"});
  choice(IOS::ACTION, {"READ", "WRITE", "READWRITE"});
  s::string position = choice(IOS::POSITION, {"ASIS", "REWIND", "APPEND"});
  bool file = node.spec(IOS::FILE) != nullptr;
  if (status == "SCRATCH" and file)
    error(at, "OPEN with STATUS='SCRATCH' cannot have FILE=");
  if ((status == "NEW" or status == "REPLACE") and not file)
    error(at, "OPEN with STATUS=" + quoted(status) + " needs FILE=");
  if (form == "UNFORMATTED" and not blank.empty())
    error(at, "BLANK= is not allowed with FORM='UNFORMATTED'");
  if (access == "DIRECT" and not position.empty())
    error(at, "POSITION= is not allowed with ACCESS='DIRECT'");
  if (access == "APPEND" and not position.empty() and position != "APPEND")
    error(at, "ACCESS='APPEND' conflicts with POSITION=" + quoted(position));
  if (const IoSpec* recl = node.spec(IOS::RECL)) {
    s::optional<long long> n = const_int(recl->value, at);
    if (n and *n <= 0) error(at, "RECL= must be positive");
  }
}

// The constant value of a CHARACTER specifier, upper case without
// trailing blanks; nullopt when absent or not constant.
s::optional<s::string> Parser::spec_text(const IoStmt& node, IOS kind) const {
  const IoSpec* spec = node.spec(kind);
  if (spec == nullptr or spec->value == nullptr) return s::nullopt;
  s::optional<s::string> text = const_chars(spec->value);
  if (not text) return s::nullopt;
  while (not text->empty() and text->back() == ' ')
    text->pop_back();
  for (char& c : *text)
    c = static_cast<char>(s::toupper(static_cast<unsigned char>(c)));
  return text;
}

// Value of a constant CHARACTER expression: quoted constants, PARAMETERs
// (at their declared length, as gfortran pads or truncates them),
// substrings with constant bounds, concatenations of those and TRIM,
// ADJUSTL, ADJUSTR, REPEAT, CHAR and ACHAR of constants; nullopt for
// anything else, or when folding would exceed CONST_CHAR_STEPS or
// MAX_CONST_CHARS. A PARAMETER is folded once (param_chars), so chains of
// PARAMETERs cost their own size.
s::optional<s::string> Parser::const_chars(const ASTNode* node) const {
  int steps = CONST_CHAR_STEPS;
  auto fold = [&](this auto& self, const ASTNode* n)
      -> s::optional<s::string> {
    if (--steps < 0) return s::nullopt;
    if (auto* lit = dynamic_cast<const Lit*>(n)) {
      if (lit->type.type != TY::CHARACTER or lit->value.empty() or
          (lit->value.front() != '\'' and lit->value.front() != '"'))
        return s::nullopt;
      return unquoted(lit->value);
    }
    if (auto* v = dynamic_cast<const Var*>(n)) {
      auto sym = mSymbols->find(v->name);
      if (not sym or not sym->get().is_param() or sym->get().is_array())
        return s::nullopt;
      return param_chars(*sym->get().param);
    }
    if (auto* element = dynamic_cast<const Indexing*>(n)) {
      if (element->rtype.type != TY::CHARACTER) return s::nullopt;
      auto value = param_element(*element, peek());
      return value ? s::optional(s::move(value->text)) : s::nullopt;
    }
    if (auto* sub = dynamic_cast<const Substring*>(n)) {
      s::optional<s::string> whole = self(sub->target);
      if (not whole) return s::nullopt;
      long long size = static_cast<long long>(whole->size());
      s::optional<long long> from =
          sub->first ? const_int(sub->first, peek()) : 1;
      s::optional<long long> to =
          sub->last ? const_int(sub->last, peek()) : size;
      // parse_substring checked constant bounds of a fixed-length target
      if (not from or not to) return s::nullopt;
      if (*from > *to) return s::string();
      if (*from < 1 or *to > size) return s::nullopt;
      return whole->substr(static_cast<s::size_t>(*from - 1),
                           static_cast<s::size_t>(*to - *from + 1));
    }
    if (auto* c = dynamic_cast<const Call*>(n)) {
      if (c->known != nullptr)
        return c->known->type.type == TY::CHARACTER
            ? s::optional(c->known->text) : s::nullopt;
      s::string name = SymbolTable::key(c->name);
      const s::vector<ASTNode*>& args = c->arguments;
      if (args.empty() or not any_intrinsic_of(name, resolve(c->name)))
        return s::nullopt;
      if (name == "CHAR" or name == "ACHAR") {
        s::optional<long long> code = const_int(args[0], peek());
        if (not code or *code < 0 or *code > 255) return s::nullopt;
        return s::string(1, static_cast<char>(*code));
      }
      if (name != "TRIM" and name != "ADJUSTL" and name != "ADJUSTR" and
          name != "REPEAT")
        return s::nullopt;
      s::optional<s::string> text = self(args[0]);
      if (not text) return s::nullopt;
      if (name == "REPEAT") {
        s::optional<long long> count = const_int(args[1], peek());
        if (not count or *count < 0 or
            (not text->empty() and
             *count > static_cast<long long>(MAX_CONST_CHARS / text->size())))
          return s::nullopt;
        s::string out;
        for (long long i = 0; i < *count and not text->empty(); ++i)
          out += *text;
        return out;
      }
      s::size_t first = s::min(text->find_first_not_of(' '), text->size());
      s::size_t end = text->find_last_not_of(' ') + 1;
      if (name == "TRIM") return text->substr(0, end);
      s::string blanks(name == "ADJUSTL" ? first : text->size() - end, ' ');
      return name == "ADJUSTL" ? text->substr(first) + blanks
                               : blanks + text->substr(0, end);
    }
    auto* cat = dynamic_cast<const BinaryOp*>(n);
    if (cat == nullptr or cat->op != BOP::CAT) return s::nullopt;
    return fold_left_chain(
        n, [](const BinaryOp& op) { return op.op == BOP::CAT; }, self,
        [&](const BinaryOp& op, s::optional<s::string> left)
            -> s::optional<s::string> {
          // the chain's inner operations count as steps too
          if (&op != cat and --steps < 0) return s::nullopt;
          if (not left) return s::nullopt;
          s::optional<s::string> right = self(op.right);
          if (not right or left->size() + right->size() > MAX_CONST_CHARS)
            return s::nullopt;
          return *left + *right;
        });
  };
  return fold(node);
}

// The value of a CHARACTER PARAMETER at its declared length, cached per
// Param (slice B caches numeric values the same way).
const s::optional<s::string>& Parser::param_chars(const Param& param) const {
  auto it = mParamChars.find(&param);
  if (it != mParamChars.end()) return it->second;
  FunType type = param.type;
  s::optional<s::string> text;
  bool fixed = type.type == TY::CHARACTER and not type.varlen;
  if (not fixed or type.size <= MAX_CONST_CHARS)
    text = const_chars(param.value);
  if (text and fixed) text->resize(type.size, ' ');
  return mParamChars.emplace(&param, s::move(text)).first->second;
}

// item {, item}. mMatch pairs the parentheses of the list once, so that
// implied_do_ahead skips inner groups in O(1).
void Parser::parse_io_list(IoStmt& node, bool input) {
  mMatchBase = mPos;
  mMatch.assign(mEnd - mPos, mEnd);
  s::vector<s::size_t> open;
  for (s::size_t i = mPos; i < mEnd; ++i) {
    TT type = tok(i).type;
    if (type == TT::LPAREN) {
      open.push_back(i);
    } else if (type == TT::RPAREN and not open.empty()) {
      mMatch[open.back() - mMatchBase] = i;
      open.pop_back();
    }
  }
  auto item = input ? &Parser::parse_input_item : &Parser::parse_output_item;
  do {
    append(node.items, (this->*item)());
  } while (accept(TT::COMMA));
}

// The '(' at mPos opens an implied DO: '=' at its top level, as in (A(I),
// I = 1, N), unlike (X + 1) * 2 or a complex constant. Each group is
// scanned once, when an item starts with it.
bool Parser::implied_do_ahead() const {
  s::size_t close = mMatch[mPos - mMatchBase];
  for (s::size_t i = mPos + 1; i < close; ++i) {
    TT type = tok(i).type;
    if (type == TT::LPAREN) i = mMatch[i - mMatchBase];
    else if (type == TT::EQUALS) return true;
  }
  return false;
}

// A variable, array element, substring, array or implied DO of those; not
// a PARAMETER, an expression or an active DO variable.
s::unique_ptr<ASTNode> Parser::parse_input_item() {
  const Token& t = peek();
  if (at(TT::LPAREN)) {
    if (implied_do_ahead())
      return parse_implied_do(&Parser::parse_input_item, LL::IO);
    error(t, "READ item must be a variable, array element, substring, array "
          "or implied DO list");
  }
  Expr item = parse_expr();
  check_variable(item.node.get(), t, "READ", false);
  return s::move(item.node);
}

// Any expression or implied DO, but not a whole assumed-size array.
s::unique_ptr<ASTNode> Parser::parse_output_item() {
  const Token& t = peek();
  if (at(TT::LPAREN) and implied_do_ahead())
    return parse_implied_do(&Parser::parse_output_item, LL::IO);
  Expr item = parse_expr();
  if (auto* v = dynamic_cast<const Var*>(item.node.get());
      v != nullptr and assumed_size(v->name))
    error(t, "assumed-size array " + quoted(v->name) + " cannot be an I/O "
          "list item without subscripts");
  return s::move(item.node);
}

// node is a variable the statement defines: a Var (scalar when scalar),
// Indexing or Substring; what names the definer in messages.
void Parser::check_variable(
    const ASTNode* node,
    const Token& at,
    s::string_view what,
    bool scalar) const
{
  const ASTNode* root = node;
  if (auto* sub = dynamic_cast<const Substring*>(node)) root = sub->target;
  if (auto* element = dynamic_cast<const Indexing*>(root)) {
    if (element->constant)
      error(at, "PARAMETER " + quoted(element->variable->name) +
            " cannot be defined by " + s::string(what));
    return;
  }
  auto* v = dynamic_cast<const Var*>(root);
  if (v == nullptr)
    error(at, scalar ? s::string(what) + " must be a variable, array "
                       "element or substring"
                     : s::string(what) + " item must be a variable, array "
                       "element, substring, array or implied DO list");
  NameInfo info = resolve(v->name);
  if (info.param)
    error(at, "PARAMETER " + quoted(v->name) + " cannot be defined by " +
          s::string(what));
  if (info.procedure or info.stmt_func)
    error(at, quoted(v->name) + " is not a variable");
  if (info.is_array and scalar)
    error(at, s::string(what) + " must be scalar, not the array " +
          quoted(v->name));
  if (assumed_size(v->name))
    error(at, "assumed-size array " + quoted(v->name) + " cannot be an I/O "
          "list item without subscripts");
  check_not_do_var(v->name, at, what);
}

// name is an array whose last upper bound is *.
bool Parser::assumed_size(s::string_view name) const {
  auto sym = mSymbols->find(name);
  if (not sym or not sym->get().is_array()) return false;
  auto* last = dynamic_cast<const Bound*>(sym->get().dims->back());
  return last != nullptr and is_star(last->upper);
}

} // namespace f77i
