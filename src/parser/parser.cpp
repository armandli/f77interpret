#include <parser.h>

#include <cassert>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <exception.h>
#include <parser_util.h>
#include <storage_layout.h>
#include <typing.h>

namespace f77i {

namespace {

// Executable statements end the statement-function part of a unit; the set
// includes keywords later slices implement so the rule stays in one place.
bool is_executable_keyword(TT type) {
  switch (type) {
  case TT::IF: case TT::ELSE: case TT::ELSEIF: case TT::ENDIF: case TT::DO:
  case TT::ENDDO: case TT::CONTINUE: case TT::GOTO: case TT::STOP:
  case TT::PAUSE: case TT::CALL: case TT::RETURN: case TT::READ:
  case TT::WRITE: case TT::PRINT: case TT::OPEN: case TT::CLOSE:
  case TT::INQUIRE: case TT::REWIND: case TT::BACKSPACE: case TT::ENDFILE:
  case TT::ASSIGN:
    return true;

  default:
    return false;
  }
}

// Specification statements that F77 3.5 places before the executable ones
// (type statements are recognized by Parser::type_keyword_end).
bool is_specification_keyword(TT type) {
  switch (type) {
  case TT::IMPLICIT: case TT::DIMENSION: case TT::COMMON: case TT::PARAMETER:
  case TT::EQUIVALENCE: case TT::EXTERNAL: case TT::INTRINSIC: case TT::SAVE:
  case TT::DATA: case TT::INTERFACE:
    return true;

  default:
    return false;
  }
}

// Storage sizes and offsets past 2**40 bytes are left unchecked, so sums of
// them stay within 64 bits.
constexpr long long MAX_STORAGE = 1LL << 40;

// The variable an EQUIVALENCE item names.
const Var* item_var(const ASTNode* item) {
  if (auto* sub = dynamic_cast<const Substring*>(item)) item = sub->target;
  if (auto* e = dynamic_cast<const Indexing*>(item)) return e->variable;
  return dynamic_cast<const Var*>(item);
}

// Precedence levels of the operators, loosest first. The right operand of +
// and - is a SIGNED_TERM, a product that may have a sign, that of * / and **
// a SIGNED_POWER.
enum Level : int {
  NONE = -1, EQV, OR, AND, NOT, RELATION, CONCAT, ADD, SIGNED_TERM, MUL,
  SIGNED_POWER, POWER,
};

struct BinaryOperator {
  BOP op;
  Level level;    // NONE for a token that is no binary operator
};

BinaryOperator binary_operator(TT type) {
  switch (type) {
  case TT::EQV:    return {BOP::EQV, EQV};
  case TT::NEQV:   return {BOP::NEQV, EQV};
  case TT::OR:     return {BOP::OR, OR};
  case TT::AND:    return {BOP::AND, AND};
  case TT::EQ:     return {BOP::EQ, RELATION};
  case TT::NE:     return {BOP::NE, RELATION};
  case TT::LT:     return {BOP::LT, RELATION};
  case TT::LE:     return {BOP::LE, RELATION};
  case TT::GT:     return {BOP::GT, RELATION};
  case TT::GE:     return {BOP::GE, RELATION};
  case TT::DSLASH: return {BOP::CAT, CONCAT};
  case TT::PLUS:   return {BOP::ADD, ADD};
  case TT::MINUS:  return {BOP::SUB, ADD};
  case TT::STAR:   return {BOP::MUL, MUL};
  case TT::SLASH:  return {BOP::DIV, MUL};
  case TT::DSTAR:  return {BOP::POW, POWER};
  default:         return {BOP::ADD, NONE};
  }
}

// Length of a quoted character constant: quotes stripped, a doubled quote
// counts once.
s::size_t char_literal_length(s::string_view text) {
  if (text.size() < 2) return 0;
  char quote = text.front();
  s::size_t len = 0;
  for (s::size_t i = 1; i + 1 < text.size(); ++i) {
    if (text[i] == quote) ++i;
    ++len;
  }
  return len;
}

// a map keyed by normalized names, looked up by string_view
template <typename T>
using KeyMap = s::unordered_map<s::string, T, SymbolTable::KeyHash,
                                s::equal_to<>>;

// The normalized name of text, built only when text is not one already.
template <typename T>
auto find_key(const KeyMap<T>& map, s::string_view text) {
  return SymbolTable::is_key(text) ? map.find(text)
                                   : map.find(SymbolTable::key(text));
}

Expr make_binary(BOP op, Expr left, Expr right, FunType type) {
  auto node = s::make_unique<BinaryOp>(
      op, left.node.get(), right.node.get(), type);
  left.node.release();
  right.node.release();
  return Expr{s::move(node), type, s::max(left.depth, right.depth + 1)};
}

// gfortran names a Hollerith constant HOLLERITH, not CHARACTER*n
s::string operand_text(const Expr& operand) {
  if (is_hollerith(operand.node.get())) return "HOLLERITH";
  return operand.type.type == TY::UNKNOWN ? "UNKNOWN"
                                          : type_text(operand.type);
}

// An operand of // (concat) is CHARACTER, one of + - * / ** or a sign
// numeric; an UNKNOWN one was reported already or is left to the
// interpreter.
bool operand_fits(const Expr& operand, bool concat) {
  if (is_hollerith(operand.node.get())) return false;
  TY type = operand.type.type;
  return type == TY::UNKNOWN or
         (concat ? type == TY::CHARACTER : is_numeric(type));
}

// An UNKNOWN operand was reported already or is left to the interpreter.
bool non_logical(const Expr& operand) {
  return operand.type.type != TY::LOGICAL and
         operand.type.type != TY::UNKNOWN;
}

// An UNKNOWN type was reported already or is left to the interpreter, a
// Hollerith constant converts to any type.
bool assignable(FunType target, const Expr& value) {
  TY to = target.type;
  TY from = value.type.type;
  return to == TY::UNKNOWN or to == TY::VOID or from == TY::UNKNOWN or
         from == TY::VOID or is_hollerith(value.node.get()) or
         assignable(to, from);
}

} // namespace

Parser::Parser(const s::vector<Token>& tokens, const SourceMap* map)
  : mTokens(tokens),
    mMap(map),
    mSymbols(nullptr),
    mUnit(),
    mSession(),
    mSessionUnits(),
    mSessionState(),
    mStmtArgs(),
    mMatch(),
    mParamChars(),
    mStmtName(),
    mMatchBase(0),
    mPos(0),
    mEnd(0),
    mDataBudget(0),
    mEof(TT::END_OF_FILE,
         tokens.empty() ? 0 : tokens.back().lno,
         tokens.empty() ? 0 : tokens.back().llno,
         s::string_view{}),
    mLabel(kInvalidLabel),
    mInterface(false),
    mBareArg(BareArg::NONE) {}

s::unique_ptr<TransUnit> Parser::parse() {
  mPos = 0;
  mStmtArgs.clear();
  mParamChars.clear();
  mStmtName = {};
  mBareArg = BareArg::NONE;
  mInterface = false;
  mGlobalRefs.clear();
  mGlobalNames.clear();
  auto root = s::make_unique<TransUnit>();
  bool main_seen = false;
  while (next_statement()) {
    const Token& first = peek();
    s::unique_ptr<ASTNode> unit = parse_unit();
    unit->line = first.lno + 1;
    if (dynamic_cast<Prog*>(unit.get()) != nullptr) {
      if (main_seen) error(first, "a second main program");
      main_seen = true;
    }
    append(root->units, s::move(unit));
  }
  check_global_names();
  check_global_refs(*root);
  return root;
}

// gfortran checks references against the procedures defined in the same
// file: a FUNCTION (or its ENTRY) referenced with another result type or
// by CALL, a SUBROUTINE (or its ENTRY) referenced as a function. A name the
// file does not define is a function or a subroutine in all its units
// ("Global name 'f' at (1) is already being used as a FUNCTION at (2)").
void Parser::check_global_refs(const TransUnit& root) const {
  // a FUNCTION's result type; VOID for a SUBROUTINE, UNKNOWN for names
  // that are not procedures
  struct GlobalDef {
    FunType type;
    const char* kind;
  };
  KeyMap<GlobalDef> defs;
  auto define = [&](s::string_view name, FunType type, const char* kind) {
    if (not name.empty())
      defs.try_emplace(SymbolTable::key(name), GlobalDef{type, kind});
  };
  for (const ASTNode* unit : root.units) {
    const CmpStmt* body = nullptr;
    if (auto* f = dynamic_cast<const Function*>(unit)) {
      define(f->name, f->return_type, "FUNCTION");
      body = &f->body;
    } else if (auto* sub = dynamic_cast<const Sub*>(unit)) {
      define(sub->name, FunType(TY::VOID), "SUBROUTINE");
      body = &sub->body;
    } else if (auto* p = dynamic_cast<const Prog*>(unit)) {
      define(p->name, FunType(TY::UNKNOWN), "main program");
    } else if (auto* bd = dynamic_cast<const BlockData*>(unit)) {
      define(bd->name, FunType(TY::UNKNOWN), "BLOCK DATA unit");
    }
    if (body == nullptr) continue;
    for (const ASTNode* stmt : body->stmts)
      if (auto* e = dynamic_cast<const Entry*>(stmt))
        define(e->name, e->rtype,
               e->rtype.type == TY::VOID ? "SUBROUTINE" : "FUNCTION");
  }
  // the first reference to each name the file does not define
  KeyMap<const GlobalRef*> undefined;
  for (const GlobalRef& ref : mGlobalRefs) {
    s::string_view text = ref.at->value;
    auto it = find_key(defs, text);
    if (it == defs.end()) {
      if (ref.gnu_intrinsic) continue;
      const GlobalRef& first =
          *undefined.try_emplace(SymbolTable::key(text), &ref).first->second;
      if (first.call != ref.call)
        error(*ref.at, "global name " + quoted(text) + " is already being "
              "used as a " + (first.call ? "SUBROUTINE" : "FUNCTION") +
              " at " + where(first.at->lno + 1));
      continue;
    }
    FunType def = it->second.type;
    s::string name = quoted(text);
    s::string kind = it->second.kind;
    if (def.type == TY::UNKNOWN or (ref.call != (def.type == TY::VOID)))
      error(*ref.at, name + " is a " + kind + " of this file, not a " +
            (ref.call ? "subroutine" : "function"));
    if (ref.call) continue;
    bool lengths = def.type != TY::CHARACTER or def.varlen or
                   ref.type.varlen or def.size == ref.type.size;
    if (ref.type.type != TY::UNKNOWN and
        (def.type != ref.type.type or not lengths or
         (def.type != TY::CHARACTER and def.size != ref.type.size)))
      error(*ref.at, "return type mismatch of function " + name +
            ": referenced as " + type_text(ref.type) + ", defined as " +
            type_text(def));
  }
}

// gfortran's global namespace: two units or ENTRY names of the file share
// no name ("Global name 's' at (1) is already being used as a SUBROUTINE at
// (2)", two blank BLOCK DATA units neither), nor does a COMMON block and a
// unit, ENTRY or procedure the file references ("COMMON block 's' at (1)
// uses the same global identifier as entity at (2)", "Global name 'q' at
// (1) is already being used as a COMMON at (2)"). A conflict with a unit
// or ENTRY is reported at the COMMON, one with a reference at the later of
// the two, of several conflicts the first in the file.
void Parser::check_global_names() const {
  KeyMap<const GlobalName*> units;
  KeyMap<const Token*> commons;
  const GlobalName* blank = nullptr;
  for (const GlobalName& g : mGlobalNames) {
    if (g.kind == nullptr) {
      commons.try_emplace(SymbolTable::key(g.name), g.at);
      continue;
    }
    if (g.name.empty()) {
      if (blank != nullptr)
        error(*g.at, "blank BLOCK DATA conflicts with the blank BLOCK DATA "
              "at " + where(blank->at->lno + 1));
      blank = &g;
      continue;
    }
    auto [it, fresh] = units.try_emplace(SymbolTable::key(g.name), &g);
    if (not fresh)
      error(*g.at, "global name " + quoted(g.name) + " is already being "
            "used as a " + it->second->kind + " at " +
            where(it->second->at->lno + 1));
  }
  if (commons.empty()) return;
  // the first reference of each COMMON block name
  KeyMap<const GlobalRef*> refs;
  for (const GlobalRef& ref : mGlobalRefs) {
    if (ref.gnu_intrinsic) continue;
    auto common = find_key(commons, ref.at->value);
    if (common != commons.end()) refs.try_emplace(common->first, &ref);
  }
  const Token* first = nullptr;
  s::string message;
  for (const auto& [key, common] : commons) {
    auto unit = units.find(key);
    auto ref = refs.find(key);
    // a unit or ENTRY: reported at the COMMON (gfortran); a reference: at
    // the later of the two
    const Token* entity = nullptr;
    s::string what;
    if (unit != units.end()) {
      entity = unit->second->at;
      what = s::string("the ") + unit->second->kind + " " +
             quoted(unit->second->name);
    } else if (ref != refs.end()) {
      entity = ref->second->at;
      what = (ref->second->call ? "the subroutine " : "the function ") +
             quoted(entity->value) + " referenced";
    } else {
      continue;
    }
    bool at_common = unit != units.end() or s::less<>{}(entity, common);
    const Token* at = at_common ? common : entity;
    if (first != nullptr and not s::less<>{}(at, first)) continue;
    first = at;
    message = at_common
        ? "COMMON block /" + key + "/ uses the same global name as " + what +
          " at " + where(entity->lno + 1)
        : "global name " + quoted(entity->value) + " is already being used "
          "as a COMMON block at " + where(common->lno + 1);
  }
  if (first != nullptr) error(*first, message);
}

s::vector<const ASTNode*> Parser::parse_block(s::size_t first) {
  if (not mSession) {
    mSession = s::make_unique<Prog>(s::string_view{}, CmpStmt{});
    mSessionUnits = s::make_unique<TransUnit>();
    begin_unit(mSession->symbols, {}, {}, UK::MAIN);
    mUnit.body = &mSession->body;
    mSessionState = s::move(mUnit);
    mSymbols = nullptr;
  }
  mPos = first;
  const Token& last = mTokens.empty() ? mEof : mTokens.back();
  mEof = Token(TT::END_OF_FILE, last.lno, last.llno, s::string_view{});
  mStmtArgs.clear();
  mStmtName = {};
  mBareArg = BareArg::NONE;
  mInterface = false;
  mParamChars.clear();  // a failed earlier block may have freed its keys
  // a session has no file-wide checks (Parser::check_global_refs,
  // check_global_names)
  mGlobalRefs.clear();
  mGlobalNames.clear();
  mBefore.reset();
  mUnitsBefore = mSessionUnits->units.size();
  if (not next_statement()) return {};
  // nothing before this makes or frees nodes: a block of comments keeps them
  if (not s::exchange(mBoundsKept, false)) mBounds = BoundCache{};
  s::vector<const ASTNode*> added = at_unit_header()
      ? parse_session_units() : parse_session_statements();
  mBoundsKept = true;
  return added;
}

// Units are kept only when the whole block parses.
s::vector<const ASTNode*> Parser::parse_session_units() {
  s::vector<s::unique_ptr<ASTNode>> units;
  do {
    if (not at_unit_header())
      error(peek(), "statements after a program unit must start a new "
            "block");
    if (at(TT::PROGRAM))
      error(peek(), "PROGRAM statement in an interactive session (enter "
            "the main program's statements directly)");
    int line = peek().lno + 1;
    units.push_back(parse_unit());
    units.back()->line = line;
  } while (next_statement());
  s::vector<const ASTNode*> added;
  for (s::unique_ptr<ASTNode>& unit : units) {
    added.push_back(unit.get());
    append(mSessionUnits->units, s::move(unit));
  }
  return added;
}

// The block's statements go to the session body; on an error the body,
// symbol table and unit state are restored.
s::vector<const ASTNode*> Parser::parse_session_statements() {
  CmpStmt& body = mSession->body;
  s::size_t old_size = body.stmts.size();
  SymbolTable saved = mSession->symbols;
  mSymbols = &mSession->symbols;
  mUnit = mSessionState;
  try {
    do {
      if (at_end_statement())
        error(peek(), "END statement in an interactive session (the "
              "session ends with the input)");
      if (at_unit_header())
        error(peek(), "a program unit must start a new block");
      parse_statement();
      end_statement();
    } while (next_statement());
    if (not mUnit.constructs.empty())
      error(*mUnit.constructs.back().at,
            describe(mUnit.constructs.back()) + " is not closed at the end "
            "of the block");
    check_unit();
  } catch (const syntax_error&) {
    for (s::size_t i = old_size; i < body.stmts.size(); ++i)
      delete body.stmts[i];
    body.stmts.resize(old_size);
    mSession->symbols = s::move(saved);
    mSymbols = nullptr;
    throw;
  }
  // the checks are done; tokens of earlier blocks are not kept
  mUnit.label_refs.clear();
  mUnit.deferred.clear();
  mBefore.emplace(s::move(saved), s::move(mSessionState), old_size);
  mSessionState = s::move(mUnit);
  mSymbols = nullptr;
  return {body.stmts.begin() + static_cast<s::ptrdiff_t>(old_size),
          body.stmts.end()};
}

void Parser::discard_block() {
  auto cut = [](s::vector<ASTNode*>& nodes, s::size_t size) {
    for (s::size_t i = size; i < nodes.size(); ++i)
      delete nodes[i];
    nodes.resize(size);
  };
  cut(mSessionUnits->units, mUnitsBefore);
  if (not mBefore) return;
  cut(mSession->body.stmts, mBefore->statements);
  mSession->symbols = s::move(mBefore->symbols);
  mSessionState = s::move(mBefore->state);
  mBefore.reset();
  mBoundsKept = false;
}

// ------------------------------------------------------------------
// token access and errors
// ------------------------------------------------------------------

s::string_view Parser::expect_name(s::string_view what) {
  if (mPos >= mEnd or not is_name(peek().type))
    error(peek(), "expected " + s::string(what) + ", found " +
          (mPos < mEnd ? "'" + s::string(peek().value) + "'"
                       : s::string("end of statement")));
  return tok(mPos++).value;
}

// ------------------------------------------------------------------
// statement framing
// ------------------------------------------------------------------

// Skips empty statements and frames the next one; false at end of file.
bool Parser::next_statement() {
  while (tok(mPos).type == TT::NEWLINE)
    ++mPos;
  if (tok(mPos).type == TT::END_OF_FILE) return false;
  begin_statement();
  return true;
}

void Parser::begin_statement() {
  mLabel = kInvalidLabel;
  // a syntax_error may have left an interactive session's counts
  mExprDepth = 0;
  mNesting = 0;
  mOpenConstructors = 0;
  mSlashLists = 0;
  mItemDepth = 0;
  mLoopVars.clear();
  mPending.clear();
  mFolded.clear();
  mBoundChain = 0;
  mConstantAt = nullptr;
  mBoundUser = nullptr;
  mBoundCut = nullptr;
  mTriedTypes.clear();
  mExecStmt = false;
  mParamValue = false;
  mLengthAt = 0;
  const Token& first = tok(mPos);
  if (first.type == TT::LABEL) {
    mLabel = parse_label(first);
    ++mPos;
  }
  mEnd = mPos;
  while (tok(mEnd).type != TT::NEWLINE and tok(mEnd).type != TT::END_OF_FILE)
    ++mEnd;
  if (mPos == mEnd and mLabel != kInvalidLabel)
    error(first, "statement label " + s::string(first.value) +
          " without a statement");
}

// Value of a statement label: 1 to 5 digits, not all zero, blanks
// ignored (F77 3.4); -1 when text is not one.
int Parser::label_value(s::string_view text) {
  int value = 0;
  int digits = 0;
  for (char c : text) {
    if (c == ' ' or c == '\t') continue;
    if (not s::isdigit(static_cast<unsigned char>(c)) or ++digits > 5)
      return -1;
    value = value * 10 + (c - '0');
  }
  return digits == 0 or value == 0 ? -1 : value;
}

// A statement label in a statement (GO TO 10, DO 10, CALL S(*10)),
// recorded for the checks at END.
int Parser::parse_label_ref(LR kind) {
  if (not at(TT::INT_LITERAL))
    error(peek(), "expected a statement label, found " +
          (mPos < mEnd ? "'" + s::string(peek().value) + "'"
                       : s::string("end of statement")));
  const Token& t = tok(mPos++);
  int value = parse_label(t);
  add_label_ref(t, value, kind);
  return value;
}

// ( label {, label} ). The lexer reads a two-label list after a comma
// (GO TO I, (10, 20)) as one complex constant token.
s::vector<int> Parser::parse_label_list(LR kind) {
  s::vector<int> labels;
  if (at(TT::CMPX_LITERAL)) {
    const Token& t = peek();
    s::string_view text = t.value.substr(1, t.value.size() - 2);
    s::size_t comma = text.find(',');
    for (s::string_view part : {text.substr(0, comma),
                                text.substr(comma + 1)}) {
      int value = label_value(part);
      if (value < 0)
        error(t, "expected a statement label, found " + quoted(part));
      add_label_ref(t, value, kind);
      labels.push_back(value);
    }
    ++mPos;
    return labels;
  }
  expect(TT::LPAREN, "'('");
  do {
    labels.push_back(parse_label_ref(kind));
  } while (accept(TT::COMMA));
  expect(TT::RPAREN, "')'");
  return labels;
}

// F77 has no reserved words, so the statement shape decides: a name followed
// by up to two parenthesized groups and '=' is an assignment (IF(I) = 1,
// REAL = 2.0); DO with a top-level ',' after its '=' is a DO loop.
Parser::StmtKind Parser::classify() const {
  if (is_name(peek().type)) {
    s::size_t i = mPos + 1;
    for (int group = 0; group < 2 and tok(i).type == TT::LPAREN; ++group)
      i = matching_paren(i) + 1;
    if (i < mEnd and tok(i).type == TT::EQUALS) return StmtKind::ASSIGNMENT;
  }
  if (peek().type == TT::DO) {
    for (s::size_t i = mPos; i < mEnd; ++i)
      if (tok(i).type == TT::EQUALS)
        return has_top_level(TT::COMMA, i + 1)
            ? StmtKind::DO_LOOP : StmtKind::KEYWORD;
  }
  return StmtKind::KEYWORD;
}

// ------------------------------------------------------------------
// program units
// ------------------------------------------------------------------

void Parser::begin_unit(
    SymbolTable& table,
    const s::vector<s::string_view>& dummies,
    s::string_view function,
    UK kind)
{
  mSymbols = &table;
  mUnit = UnitState{};
  mUnit.function = function;
  mUnit.kind = kind;
  mUnit.interface = mInterface;
  mUnit.first_ref = mGlobalRefs.size();
  open_block("unit", 0, 0);
  for (s::string_view name : dummies)
    if (name != "*") table.declare(name).dummy = true;
}

// The checks that need every statement of the unit (an interactive session
// runs them after each block).
void Parser::check_unit() {
  check_labels();
  if (mUnit.storage_changed) {
    retype_equivalenced();
    check_storage();
    mUnit.storage_changed = false;
  }
  uset<s::string> common_storage;
  if (mUnit.kind == UK::BLOCK_DATA or
      s::ranges::find(mUnit.deferred, DK::SAVED_NAME, &Deferred::kind) !=
          mUnit.deferred.end())
    common_storage = equivalent_to_common();
  for (const Deferred& d : mUnit.deferred) {
    auto sym = mSymbols->find(d.name);
    bool dummy = sym and sym->get().dummy;
    bool param = sym and sym->get().is_param();
    switch (d.kind) {
    case DK::BOUND_VAR: {
      if (not dummy and not param and not (sym and sym->get().in_common))
        error(*d.at, "'" + s::string(d.name) + "' in an array bound must be "
              "a constant, dummy argument or COMMON variable");
      if (mSymbols->type_of(d.name, sym).type != TY::INTEGER)
        error(*d.at, "'" + s::string(d.name) + "' in an array bound must "
              "be INTEGER");
    }

    break; case DK::BOUND_ARG: case DK::LENGTH_VAR: {
      s::string where = d.kind == DK::BOUND_ARG ? "an array bound"
                                                : "a CHARACTER length";
      if (not dummy and not param and not (sym and sym->get().in_common))
        error(*d.at, quoted(d.name) + " in " + where + " must be a "
              "constant, dummy argument or COMMON variable");
      if (mUnit.implicit_none and
          mSymbols->type_of(d.name, sym).type == TY::UNKNOWN)
        error(*d.at, "symbol " + quoted(d.name) + " has no IMPLICIT type");
    }

    // gfortran: "Automatic object 't' cannot have the SAVE attribute",
    // "Non-constant character length in DATA statement", "COMMON variable
    // 't' must have constant character length"
    break; case DK::AUTOMATIC: {
      // a type statement after IMPLICIT CHARACTER*(N) may fix the length
      if (not sym or not mSymbols->type_of(d.name, sym).varlen) break;
      const Symbol& entry = sym->get();
      // a PARAMETER takes its value's length; an ENTRY may make it a dummy
      if (entry.is_param() or entry.dummy) break;
      const char* what = entry.saved ? "have the SAVE attribute"
                       : entry.initialized ? "be in DATA"
                       : entry.in_common ? "be in COMMON"
                       : entry.equivalenced ? "be in EQUIVALENCE" : nullptr;
      if (what != nullptr)
        error(*d.at, "automatic object " + quoted(d.name) + " with a "
              "non-constant length cannot " + what);
    }

    // an external function may be declared CHARACTER*(*) (passed on as an
    // argument; referencing it is an error, parse_name_ref)
    break; case DK::ASSUMED_LENGTH:
      if (not dummy and not param and
          not (sym and sym->get().external) and
          SymbolTable::key(d.name) != SymbolTable::key(mUnit.function) and
          not (mUnit.kind == UK::FUNCTION and
               mUnit.entry_names.contains(SymbolTable::key(d.name))))
        error(*d.at, "'" + s::string(d.name) + "' of length (*) must be a "
              "dummy argument, PARAMETER or a function result");

    break; case DK::ASSUMED_SIZE:
      if (not dummy) assumed_size_error(*d.at);

    // gfortran: "COMMON attribute conflicts with SAVE attribute"
    break; case DK::SAVED_NAME:
      if (common_storage.contains(SymbolTable::key(d.name)))
        error(*d.at, quoted(d.name) + ", which EQUIVALENCE joins to a COMMON "
              "variable, cannot be saved");

    break; case DK::SAVED_BLOCK:
      if (not mUnit.common_blocks.contains(SymbolTable::key(d.name)))
        error(*d.at, "SAVE of COMMON block /" + s::string(d.name) +
              "/ which the unit does not declare");

    break; case DK::ASSIGNED_GOTO:
      if (not mUnit.assigned.contains(SymbolTable::key(d.name)))
        error(*d.at, "variable " + quoted(d.name) + " of an assigned GO TO "
              "is never given a label by ASSIGN");

    break; case DK::ASSIGNED_FORMAT:
      if (not mUnit.assigned.contains(SymbolTable::key(d.name)))
        error(*d.at, "variable " + quoted(d.name) + " used as a format is "
              "never given a FORMAT label by ASSIGN");

    // gfortran: "Function 'f' is declared CHARACTER(*) and cannot be used
    // at (1) since it is not a dummy argument"
    break; case DK::ASSUMED_FUNCTION:
      if (not dummy)
        error(*d.at, "function " + quoted(d.name) + " is declared "
              "CHARACTER*(*) and cannot be referenced since it is not a "
              "dummy argument");

    // gfortran: "Variable 'b' is used at (1) before the ENTRY statement in
    // which it is a parameter"; a subroutine is no variable, nor is an
    // EXTERNAL name without a type
    break; case DK::ENTRY_DUMMY: {
      const Symbol& entry = sym->get();
      if (not entry.sub_ref and
          (not entry.external or entry.typed or entry.func_ref))
        error(*d.at, "variable " + quoted(d.name) + " is used before the "
              "ENTRY statement in which it is a dummy argument");
    }

    // gfortran: "Symbol 'f' at (1) has no IMPLICIT type", unless a CALL or
    // reference elsewhere in the unit makes it a procedure
    break; case DK::UNTYPED_ARG: case DK::UNTYPED_NAME:
      if (not (sym and (sym->get().is_procedure() or sym->get().typed)))
        error(*d.at, "symbol " + quoted(d.name) + " has no IMPLICIT type");

    break; case DK::BLOCK_DATA_COMMON:
      if (not (sym and sym->get().in_common) and
          not common_storage.contains(SymbolTable::key(d.name)))
        error(*d.at, "BLOCK DATA initializes " + quoted(d.name) + ", which "
              "is not in COMMON");

    break; default:
      assert(false); // should never get here
    }
  }
}

// ------------------------------------------------------------------
// statement labels
// ------------------------------------------------------------------

const char* Parser::label_kind_name(LK kind) {
  switch (kind) {
  case LK::FORMAT:  return "a FORMAT statement";
  case LK::ELSE:    return "an ELSE statement";
  case LK::ELSE_IF: return "an ELSE IF statement";
  case LK::ENTRY:   return "an ENTRY statement";
  case LK::NOT_EXECUTABLE: return "a non-executable statement";
  default:          return "an executable statement";
  }
}

const char* Parser::label_ref_name(LR kind) {
  switch (kind) {
  case LR::ERR:    return "ERR= label ";
  case LR::END:    return "END= label ";
  case LR::FMT:    return "FORMAT label ";
  case LR::ASSIGN: return "ASSIGN label ";
  default:         return "label ";
  }
}

// Every reference names a label of the unit: a FORMAT for FMT=, a branch
// target or FORMAT for ASSIGN, and for a branch an executable statement
// other than ELSE, ELSE IF and ENTRY in the referencing block or one
// enclosing it.
void Parser::check_labels() const {
  for (const LabelRef& ref : mUnit.label_refs) {
    auto it = mUnit.labels.find(ref.label);
    if (it == mUnit.labels.end())
      error(*ref.at, s::string(label_ref_name(ref.kind)) +
            s::to_string(ref.label) + " is never defined");
    check_label_ref(ref, it->second);
  }
}

void Parser::check_label_ref(const LabelRef& ref, const LabelDef& def) const {
  s::string what = label_ref_name(ref.kind) + s::to_string(ref.label);
  s::string at = " at " + where(def.line);
  if (ref.kind == LR::FMT) {
    if (def.kind != LK::FORMAT)
      error(*ref.at, what + " names " + label_kind_name(def.kind) + at +
            ", not a FORMAT statement");
    return;
  }
  if (ref.kind == LR::ASSIGN) {
    if (def.kind != LK::FORMAT and def.kind != LK::TARGET)
      error(*ref.at, what + " names " + label_kind_name(def.kind) + at +
            ", which is neither a branch target nor a FORMAT statement");
    return;
  }
  if (def.kind != LK::TARGET)
    error(*ref.at, what + " names " + label_kind_name(def.kind) + at +
          ", which is not a branch target");
  if (contains(def.block, ref.block) or contains(def.shared, ref.block))
    return;
  // the outermost block holding the target but not the branch
  int entered = def.block;
  while (not contains(mUnit.blocks[entered].parent, ref.block))
    entered = mUnit.blocks[entered].parent;
  const Block& b = mUnit.blocks[entered];
  error(*ref.at, "branch to " + what + at + " jumps into the " +
        s::string(b.what) + " at " + where(b.line) +
        " from outside it");
}

bool Parser::at_unit_header() const {
  if (classify() != StmtKind::KEYWORD) return false;
  switch (peek().type) {
  case TT::PROGRAM: case TT::SUBROUTINE: case TT::FUNCTION:
  case TT::BLOCKDATA:
    return true;

  default:
    return is_function_header();
  }
}

// Parses a unit with array bounds of its own, those of the unit around an
// INTERFACE body or of the session's main program set aside.
s::unique_ptr<ASTNode> Parser::parse_unit() {
  BoundCache outer = s::exchange(mBounds, BoundCache{});
  s::unique_ptr<ASTNode> unit = parse_unit_kind();
  mBounds = s::move(outer);
  return unit;
}

s::unique_ptr<ASTNode> Parser::parse_unit_kind() {
  if (classify() == StmtKind::KEYWORD) {
    switch (peek().type) {
    case TT::PROGRAM:
      return parse_program();

    case TT::SUBROUTINE:
      return parse_subroutine();

    case TT::FUNCTION:
      return parse_function();

    case TT::BLOCKDATA:
      return parse_block_data();

    default:
      if (is_function_header()) return parse_function();
    }
  }
  return parse_implicit_main();
}

s::unique_ptr<ASTNode> Parser::parse_program() {
  int label = mLabel;
  int line = peek().lno + 1;
  ++mPos;
  const Token& name_tok = peek();
  s::string_view name = expect_name("program name");
  add_global_name(name, name_tok, "PROGRAM");
  end_statement();
  SymbolTable table;
  begin_unit(table, {}, {}, UK::MAIN);
  define_header_label(label, line);
  mUnit.name = name;
  CmpStmt body;
  parse_body(body, true);
  finish_unit();
  auto node = s::make_unique<Prog>(name, s::move(body), label);
  node->symbols = s::move(table);
  return node;
}

s::unique_ptr<ASTNode> Parser::parse_implicit_main() {
  SymbolTable table;
  begin_unit(table, {}, {}, UK::MAIN);
  CmpStmt body;
  parse_body(body, false);
  finish_unit();
  auto node = s::make_unique<Prog>(s::string_view{}, s::move(body));
  node->symbols = s::move(table);
  return node;
}

s::unique_ptr<ASTNode> Parser::parse_subroutine() {
  int label = mLabel;
  int line = peek().lno + 1;
  ++mPos;
  const Token& name_tok = peek();
  s::string_view name = expect_name("subroutine name");
  add_global_name(name, name_tok, "SUBROUTINE");
  s::vector<s::string_view> params;
  if (at(TT::LPAREN)) params = parse_dummy_args(true);
  end_statement();
  SymbolTable table;
  begin_unit(table, params, {}, UK::SUBROUTINE);
  define_header_label(label, line);
  mUnit.name = name;
  CmpStmt body;
  parse_body(body, true);
  for (s::string_view p : params)
    if (p != "*") note_untyped(name_tok, p);
  finish_unit();
  auto node = s::make_unique<Sub>(name, s::move(params), s::move(body), label);
  node->symbols = s::move(table);
  return node;
}

// The table exists before the header is parsed: the variables of a
// CHARACTER*(len) prefix get their types there, by the default implicit
// rules (gfortran), and must be dummies or in COMMON by END.
s::unique_ptr<ASTNode> Parser::parse_function() {
  int label = mLabel;
  int line = peek().lno + 1;
  SymbolTable table;
  begin_unit(table, {}, {}, UK::FUNCTION);
  s::optional<FunType> prefix;
  s::unique_ptr<ASTNode> length;
  if (type_keyword_end(mPos) != mPos) prefix = parse_type_spec(true);
  if (mLengthAt != 0) length = reparse_length(mLengthAt);
  s::vector<Deferred> length_vars = s::move(mUnit.deferred);
  expect(TT::FUNCTION, "FUNCTION");
  const Token& name_tok = peek();
  s::string_view name = expect_name("function name");
  add_global_name(name, name_tok, "FUNCTION");
  if (not at(TT::LPAREN))
    error(peek(), "FUNCTION '" + s::string(name) +
          "' requires an argument list");
  s::vector<s::string_view> params = parse_dummy_args(false);
  end_statement();
  begin_unit(table, params, name, UK::FUNCTION);
  define_header_label(label, line);
  mUnit.name = name;
  for (const Deferred& var : length_vars) {
    Symbol& sym = table.declare(var.name);
    sym.type = table.implicit_type(var.name);
    sym.typed = true;
    sym.header = true;
  }
  mUnit.deferred = s::move(length_vars);
  if (prefix) {
    Symbol& sym = table.declare(name);
    sym.type = *prefix;
    sym.typed = true;
  }
  CmpStmt body;
  parse_body(body, true);
  // the result type may also come from a type statement in the body
  FunType rtype = table.type_of(name);
  for (s::string_view p : params)
    note_untyped(name_tok, p);
  note_untyped(name_tok, name);
  finish_unit();
  auto node = s::make_unique<Function>(
      name, s::move(params), rtype, s::move(body), label);
  node->length = length.release();
  node->symbols = s::move(table);
  return node;
}

s::unique_ptr<ASTNode> Parser::parse_block_data() {
  int label = mLabel;
  int line = peek().lno + 1;
  const Token& start = peek();
  ++mPos;
  s::string_view name;
  const Token& name_tok = mPos < mEnd ? peek() : start;
  if (mPos < mEnd) name = expect_name("block data name");
  add_global_name(name, name_tok, "BLOCK DATA");
  end_statement();
  SymbolTable table;
  begin_unit(table, {}, {}, UK::BLOCK_DATA);
  define_header_label(label, line);
  mUnit.name = name;
  CmpStmt body;
  parse_body(body, true);
  finish_unit();
  auto node = s::make_unique<BlockData>(name, s::move(body), label);
  node->symbols = s::move(table);
  return node;
}

// Statements up to and including END. header: the current statement was a
// unit header, already consumed.
void Parser::parse_body(CmpStmt& body, bool header) {
  mUnit.body = &body;
  if (header and not next_statement()) error(peek(), "missing END statement");
  while (true) {
    if (at_end_statement()) {
      check_terminal(peek(), "END");
      check_unclosed(peek());
      check_end_statement();
      // a labelled END may be a branch target
      if (mLabel != kInvalidLabel) {
        define_label(mLabel, peek().lno + 1, 0, 0, LK::TARGET);
        append_continue(body, peek());
      }
      mPos = mEnd;
      end_statement();
      return;
    }
    parse_statement();
    end_statement();
    if (not next_statement()) error(peek(), "missing END statement");
  }
}

// END, or END PROGRAM, END SUBROUTINE, END FUNCTION or END BLOCK DATA
// with an optional name (Fortran 90 forms gfortran -std=legacy accepts in
// every unit, also ending an INTERFACE body), at the END token.
bool Parser::at_end_statement() const {
  if (not at(TT::END)) return false;
  if (mPos + 1 == mEnd) return true;
  TT kind = tok(mPos + 1).type;
  if (kind != TT::PROGRAM and kind != TT::SUBROUTINE and
      kind != TT::FUNCTION and kind != TT::BLOCKDATA)
    return false;
  return mPos + 2 == mEnd or
         (mPos + 3 == mEnd and is_name(tok(mPos + 2).type));
}

// The keyword of an END statement's long form is the unit's and its name
// the unit's name (gfortran: "Expecting END SUBROUTINE statement",
// "Expected label 's' for END SUBROUTINE statement"); a main program
// without PROGRAM statement and an unnamed BLOCK DATA take no name.
void Parser::check_end_statement() const {
  if (mPos + 1 == mEnd) return;
  auto keyword = [](TT type) {
    switch (type) {
    case TT::PROGRAM:    return "PROGRAM";
    case TT::SUBROUTINE: return "SUBROUTINE";
    case TT::FUNCTION:   return "FUNCTION";
    default:             return "BLOCK DATA";
    }
  };
  TT expected = mUnit.kind == UK::MAIN ? TT::PROGRAM
              : mUnit.kind == UK::SUBROUTINE ? TT::SUBROUTINE
              : mUnit.kind == UK::FUNCTION ? TT::FUNCTION : TT::BLOCKDATA;
  const Token& kind = tok(mPos + 1);
  s::string end = s::string("END ") + keyword(kind.type);
  if (kind.type != expected)
    error(kind, end + " cannot end a " + keyword(expected) + " (expecting "
          "END " + keyword(expected) + ")");
  if (mPos + 2 == mEnd) return;
  const Token& name = tok(mPos + 2);
  if (mUnit.name.empty())
    error(name, end + " " + quoted(name.value) + " ends a unit without a "
          "name");
  if (not same_name(name.value, mUnit.name))
    error(name, end + " " + quoted(name.value) + " does not match " +
          quoted(mUnit.name));
}

// ( [dummy {, dummy}] ) with dummy a name, or * (an alternate return
// dummy, kept as "*") when alt_returns; the names must be distinct.
s::vector<s::string_view> Parser::parse_dummy_args(bool alt_returns) {
  s::vector<s::string_view> params;
  uset<s::string> seen;
  expect(TT::LPAREN, "'('");
  if (accept(TT::RPAREN)) return params;
  do {
    if (at(TT::STAR)) {
      if (not alt_returns)
        error(peek(), "alternate return dummy argument '*' is allowed only "
              "in a SUBROUTINE or its ENTRY");
      params.push_back(tok(mPos++).value);
      continue;
    }
    const Token& t = peek();
    s::string_view name = expect_name("dummy argument name");
    if (not seen.insert(SymbolTable::key(name)).second)
      error(t, "duplicate dummy argument '" + s::string(name) + "'");
    params.push_back(name);
  } while (accept(TT::COMMA));
  expect(TT::RPAREN, "')'");
  return params;
}

// type [*len] FUNCTION name
bool Parser::is_function_header() const {
  s::size_t i = type_keyword_end(mPos);
  if (i == mPos) return false;
  if (tok(i).type == TT::STAR) {
    ++i;
    if (tok(i).type == TT::LPAREN) i = matching_paren(i);
    ++i;
  }
  return i + 1 < mEnd and tok(i).type == TT::FUNCTION and
         is_name(tok(i + 1).type);
}

// Index after the type keyword starting at token i, or i when there is
// none; DOUBLE COMPLEX is two tokens.
s::size_t Parser::type_keyword_end(s::size_t i) const {
  if (i >= mEnd) return i;
  switch (tok(i).type) {
  case TT::INTEGER: case TT::REAL: case TT::DBLPREC: case TT::COMPLEX:
  case TT::LOGICAL: case TT::CHARACTER:
    return i + 1;

  case TT::DOUBLE:
    return i + 1 < mEnd and tok(i + 1).type == TT::COMPLEX ? i + 2 : i;

  default:
    return i;
  }
}

// ------------------------------------------------------------------
// statements
// ------------------------------------------------------------------

// Block statements (IF THEN, ELSE IF, ELSE, END IF, DO, END DO) open and
// close constructs; every other statement goes to the innermost open
// construct's current body, and its label may end DO loops.
void Parser::parse_statement() {
  const Token& start = peek();
  TT first = start.type;
  StmtKind stmt = classify();
  check_order(start, stmt);
  // a labelled END IF is a Continue after the If (ADR-025), so it is in
  // the enclosing block: any branch of the IF and code around it may
  // branch to it
  int block = current_block();
  if (first == TT::ENDIF and not mUnit.constructs.empty() and
      mUnit.constructs.back().kind == CK::IF)
    block = mUnit.blocks[mUnit.constructs.back().outer].parent;
  // a terminal shared by DO loops may be branched to from the body of any
  // of them (ADR-034); they are consecutive at the top of the stack
  int shared = block;
  if (ends_do_loop())
    for (s::size_t i = mUnit.constructs.size();
         i-- > 0 and mUnit.constructs[i].terminal == mLabel;)
      shared = mUnit.constructs[i].block;
  LK kind = LK::TARGET;
  bool executable = true;
  // an assignment that turns out to be a statement function clears it
  mExecStmt = stmt != StmtKind::KEYWORD or is_executable_keyword(first) or
              first == TT::IF or first == TT::ELSEIF or first == TT::ELSE or
              first == TT::ENDIF or first == TT::DO or first == TT::ENDDO;
  switch (stmt) {
  case StmtKind::ASSIGNMENT: {
    s::unique_ptr<ASTNode> node = parse_assignment();
    executable = dynamic_cast<StmtFunc*>(node.get()) == nullptr;
    if (not executable) {
      if (mUnit.kind == UK::BLOCK_DATA)
        error(start, "statement function statement is not allowed in "
              "BLOCK DATA");
      kind = LK::NOT_EXECUTABLE;
    } else if (mUnit.kind == UK::BLOCK_DATA) {
      error(start, "assignment statement is not allowed in BLOCK DATA");
    }
    add_statement(s::move(node), start);
  }

  break; case StmtKind::DO_LOOP:
    parse_do();

  break; case StmtKind::KEYWORD:
    switch (first) {
    case TT::IF:
      parse_if();

    break; case TT::ELSEIF:
      kind = LK::ELSE_IF;
      parse_else_if();

    break; case TT::ELSE:
      kind = LK::ELSE;
      parse_else();

    break; case TT::ENDIF:
      parse_end_if();

    break; case TT::DO:
      parse_do_while();

    break; case TT::ENDDO:
      parse_end_do();

    break; default:
      executable = is_executable_keyword(first);
      if (not executable)
        kind = first == TT::FORMAT ? LK::FORMAT
             : first == TT::ENTRY ? LK::ENTRY : LK::NOT_EXECUTABLE;
      CmpStmt& body = current_body();
      s::size_t old_size = body.stmts.size();
      if (not parse_specification(body)) {
        add_statement(parse_keyword_statement(), start);
      } else {
        for (s::size_t i = old_size; i < body.stmts.size(); ++i)
          body.stmts[i]->line = start.lno + 1;
        // DATA is the only specification statement allowed among the
        // executable ones (check_order), and it may end a DO loop
        end_do_loops(start);
      }
    }

  break; default:
    assert(false); // should never get here
  }
  if (mLabel != kInvalidLabel)
    define_label(mLabel, start.lno + 1, block, shared, kind);
  // F77 3.5: IMPLICIT may follow only PARAMETER, FORMAT and ENTRY
  if (first != TT::IMPLICIT and first != TT::PARAMETER and
      first != TT::FORMAT and first != TT::ENTRY)
    mUnit.implicit_open = false;
  if (executable) mUnit.executable = true;
  mExecStmt = false;
}

// F77 3.5: specification statements other than DATA precede the executable
// ones (IMPLICIT and statement functions check their own place). BLOCK
// DATA holds only specification statements other than EXTERNAL and
// INTERFACE (gfortran), an INTERFACE body only specification statements
// other than DATA and INTERFACE.
void Parser::check_order(const Token& start, StmtKind stmt) const {
  TT first = start.type;
  bool keyword = stmt == StmtKind::KEYWORD;
  bool type_stmt = keyword and type_keyword_end(mPos) != mPos and
                   not is_function_header();
  bool spec = type_stmt or (keyword and is_specification_keyword(first));
  auto name = [&]() {
    return type_stmt ? s::string("type")
         : stmt == StmtKind::ASSIGNMENT ? s::string("assignment")
         : stmt == StmtKind::DO_LOOP ? s::string("DO")
         : SymbolTable::key(start.value);
  };
  if (spec and first != TT::DATA and first != TT::IMPLICIT and
      mUnit.executable)
    error(start, name() + " statement cannot follow executable statements");
  // an unknown statement gets its own error
  if (mUnit.interface and (not keyword or first != TT::IDENTIFIER) and
      (not spec or first == TT::DATA or first == TT::INTERFACE))
    error(start, name() + " statement is not allowed in an INTERFACE body");
  // an assignment is checked once parsed: it may be a statement function
  if (mUnit.kind == UK::BLOCK_DATA and
      (stmt == StmtKind::DO_LOOP or (keyword and is_executable_keyword(first))
       or first == TT::EXTERNAL or first == TT::INTERFACE))
    error(start, name() + " statement is not allowed in BLOCK DATA");
}

// The name of a main program, SUBROUTINE or BLOCK DATA names no data or
// function in its unit (gfortran: "cannot have a type", "is not a
// variable"). That of a FUNCTION is its result, with result not allowed
// either ("PROCEDURE attribute conflicts with SAVE attribute in 'f'").
void Parser::check_unit_name(
    const Token& name,
    s::string_view what,
    bool result) const
{
  if ((mUnit.kind == UK::FUNCTION and not result) or mUnit.name.empty() or
      not same_name(name.value, mUnit.name))
    return;
  const char* unit = mUnit.kind == UK::MAIN ? "main program"
                   : mUnit.kind == UK::FUNCTION ? "FUNCTION"
                   : mUnit.kind == UK::SUBROUTINE ? "SUBROUTINE"
                   : "BLOCK DATA unit";
  error(name, quoted(name.value) + " is the name of the " + unit +
        " and cannot " + s::string(what));
}

// A CALL or function reference: a unit cannot call itself or its ENTRY
// names (gfortran: not RECURSIVE).
void Parser::check_recursion(const Token& name) const {
  if (mUnit.kind == UK::MAIN) check_unit_name(name, "be called");
  if (subprogram() and
      (same_name(name.value, mUnit.name) or
       (not mUnit.entry_names.empty() and
        mUnit.entry_names.contains(SymbolTable::key(name.value)))))
    error(name, quoted(name.value) + " cannot be called recursively from "
          "its own unit (RECURSIVE is not supported)");
}

// A CALL names a subroutine: not a function the unit references, a name
// with a type or a variable (gfortran: "'f' at (1) has a type, which is not
// consistent with the CALL at (2)", "VARIABLE attribute of 'g' conflicts
// with PROCEDURE attribute at (1)").
void Parser::check_call(const Token& name) const {
  auto sym = mSymbols->find(name.value);
  if (not sym) return;
  const Symbol& entry = sym->get();
  if (entry.is_param() or entry.is_variable())
    error(name, quoted(name.value) + " is a " +
          (entry.is_param() ? "PARAMETER" : "variable") +
          ", not a subroutine");
  if (entry.typed)
    error(name, quoted(name.value) + " has a type, so it is a function, not "
          "a subroutine");
  // PARAMETER (K = KIND(F)) took F for a function or variable
  if (entry.func_ref or entry.stmt_func or entry.inquired or
      (entry.intrinsic and not is_gnu_intrinsic_subroutine(name.value)) or
      (entry.called and not entry.sub_ref))
    error(name, quoted(name.value) + " is a function, not a subroutine");
}

// NAME(...) with NAME no array: a function, so not a name used as a variable
// before (gfortran: "Unclassifiable statement", "PROCEDURE attribute
// conflicts with COMMON attribute in 'f' at (1)").
void Parser::check_function_ref(const Token& name) const {
  auto sym = mSymbols->find(name.value);
  if (not sym) return;
  const Symbol& entry = sym->get();
  if (entry.is_param() or entry.is_variable())
    error(name, quoted(name.value) + " is a " +
          (entry.is_param() ? "PARAMETER" : "variable") +
          ", not a function or array");
  // INTRINSIC EXIT
  if (entry.intrinsic and not find_intrinsic(name.value) and
      not find_gnu_intrinsic(name.value))
    error(name, quoted(name.value) + " is an intrinsic subroutine, not a "
          "function");
}

// The bare name of an intrinsic as an actual argument is the intrinsic if
// the unit references it or names it in an INTRINSIC statement, and a
// variable otherwise.
void Parser::note_passed(const Token& name, const NameInfo& info) {
  if (not info.may_be_intrinsic) return;
  auto intrinsic = any_intrinsic_of(name.value, info);
  bool subroutine = is_gnu_intrinsic_subroutine(name.value);
  if (not subroutine and (not intrinsic or intrinsic->get().passable))
    return;
  Symbol& sym = mSymbols->declare(name.value);
  sym.passed = true;
  if (sym.intrinsic or (intrinsic and sym.func_ref) or
      (subroutine and sym.sub_ref))
    check_passed(name, intrinsic);
}

// gfortran: "Intrinsic 'derf' at (1) is not allowed as an actual argument".
// intrinsic is nullopt for an intrinsic subroutine: none may be passed.
void Parser::check_passed(
    const Token& name,
    s::optional<s::reference_wrapper<const IntrinsicInfo>> intrinsic) const
{
  auto sym = mSymbols->find(name.value);
  if (sym and sym->get().passed and
      not (intrinsic and intrinsic->get().passable))
    error(name, "intrinsic " + quoted(name.value) + " is not allowed as an "
          "actual argument");
}

// EQUIVALENCE items take their names' final types, which a type statement
// after the EQUIVALENCE may still set; substring bounds are checked against
// the final length.
void Parser::retype_equivalenced() {
  for (const PendingEquivalence& group : mUnit.equivalences) {
    for (ASTNode* item : group.node->items) {
      if (auto* sub = dynamic_cast<Substring*>(item)) {
        const Var* var = item_var(sub);
        // gfortran: "Bad array reference at (1)"
        if (sub->target == var and mSymbols->is_array(var->name))
          error(group.at, "substring of the array " + quoted(var->name) +
                " in EQUIVALENCE");
        check_substring(*sub, mSymbols->type_of(var->name), group.at, true);
        item = sub->target;
      }
      check_equivalenced(item, group.at);
      if (auto* e = dynamic_cast<Indexing*>(item)) {
        e->rtype = mSymbols->type_of(e->variable->name);
        e->variable->rtype = e->rtype;
      } else if (auto* v = dynamic_cast<Var*>(item)) {
        v->rtype = mSymbols->type_of(v->name);
      }
    }
  }
}

// The array an EQUIVALENCE item names has constant bounds, and an element as
// many subscripts (gfortran: "Array 'a' at (1) with non-constant bounds
// cannot be an EQUIVALENCE object", "Rank mismatch in array reference").
void Parser::check_equivalenced(const ASTNode* item, const Token& at) const {
  s::string_view name = item_var(item)->name;
  auto sym = mSymbols->find(name);
  auto* element = dynamic_cast<const Indexing*>(item);
  if (not sym or not sym->get().is_array()) {
    if (element != nullptr)
      error(at, quoted(name) + " in EQUIVALENCE is not an array");
    return;
  }
  const s::vector<ASTNode*>& dims = *sym->get().dims;
  for (const ASTNode* node : dims) {
    auto* bound = static_cast<const Bound*>(node);
    for (const ASTNode* limit : {bound->lower, bound->upper})
      if (limit != nullptr and non_constant(limit) != nullptr)
        error(at, "array " + quoted(name) + " in EQUIVALENCE must have "
              "constant bounds");
  }
  if (element == nullptr) return;
  s::size_t rank = element->indexes->indexes.size();
  if (rank != dims.size())
    error(at, "element of " + quoted(name) + " in EQUIVALENCE has " +
          s::to_string(rank) + (rank == 1 ? " subscript" : " subscripts") +
          ", the array " + s::to_string(dims.size()) +
          (dims.size() == 1 ? " dimension" : " dimensions"));
}

// SymbolTable keys of the names that EQUIVALENCE joins to a COMMON variable,
// also through other names. gfortran accepts such a chain only when its
// groups follow each other from the COMMON variable on.
uset<s::string> Parser::equivalent_to_common() const {
  KeyMap<s::vector<const Equivalence*>> groups;
  uset<s::string> names;
  uset<const Equivalence*> joined;
  s::vector<s::string> waiting;
  auto add = [&](s::string key) {
    if (names.insert(key).second) waiting.push_back(s::move(key));
  };
  for (const PendingEquivalence& group : mUnit.equivalences) {
    for (const ASTNode* item : group.node->items) {
      s::string key = SymbolTable::key(item_var(item)->name);
      auto sym = mSymbols->find(key);
      if (sym and sym->get().in_common) add(key);
      groups[s::move(key)].push_back(group.node);
    }
  }
  while (not waiting.empty()) {
    s::string key = s::move(waiting.back());
    waiting.pop_back();
    for (const Equivalence* group : groups[key])
      if (joined.insert(group).second)
        for (const ASTNode* item : group->items)
          add(SymbolTable::key(item_var(item)->name));
  }
  return names;
}

// Byte size of a name's storage: its type's size times its element count;
// nullopt when either is not known statically.
s::optional<long long> Parser::storage_size(
    s::string_view name,
    const Token& at) const
{
  auto sym = mSymbols->find(name);
  FunType type = mSymbols->type_of(name, sym);
  if (type.type == TY::UNKNOWN or type.type == TY::VOID or type.varlen)
    return s::nullopt;
  long long size = static_cast<long long>(type.size);
  s::optional<long long> n =
      sym and sym->get().is_array() ? array_size(sym->get(), at) : 1;
  if (not n or __builtin_mul_overflow(size, *n, &size) or size > MAX_STORAGE)
    return s::nullopt;
  return size;
}

// Byte offset of an EQUIVALENCE item in its variable's storage: the
// column-major element position times the element size, plus the
// substring start.
s::optional<long long> Parser::storage_offset(
    const ASTNode* item,
    const Token& at) const
{
  long long offset = 0;
  if (auto* sub = dynamic_cast<const Substring*>(item)) {
    s::optional<long long> first =
        sub->first != nullptr ? const_int(sub->first, at) : 1;
    if (not first) return s::nullopt;
    if (__builtin_sub_overflow(*first, 1, &offset)) return s::nullopt;
    item = sub->target;
  }
  auto* e = dynamic_cast<const Indexing*>(item);
  if (e == nullptr) return offset;
  auto sym = mSymbols->find(e->variable->name);
  if (not sym or not sym->get().is_array()) return s::nullopt;
  const s::vector<ASTNode*>& dims = *sym->get().dims;
  const s::vector<ASTNode*>& indexes = e->indexes->indexes;
  FunType type = mSymbols->type_of(e->variable->name, sym);
  if (dims.size() != indexes.size() or type.varlen) return s::nullopt;
  long long index = 0;
  long long stride = 1;
  for (s::size_t k = 0; k < dims.size(); ++k) {
    auto* bound = dynamic_cast<const Bound*>(dims[k]);
    if (bound == nullptr) return s::nullopt;
    s::optional<long long> lo = bound_value(bound->lower, at);
    s::optional<long long> hi = bound_value(bound->upper, at);
    s::optional<long long> sub = const_int(indexes[k], at);
    if (not lo or not hi or not sub) return s::nullopt;
    s::optional<long long> size = extent(*lo, *hi);
    long long step = 0;
    if (not size or __builtin_sub_overflow(*sub, *lo, &step) or
        __builtin_mul_overflow(step, stride, &step) or
        __builtin_add_overflow(index, step, &index) or
        __builtin_mul_overflow(stride, *size, &stride))
      return s::nullopt;
  }
  if (__builtin_mul_overflow(index, static_cast<long long>(type.size),
                             &index) or
      __builtin_add_overflow(offset, index, &offset) or
      offset < -MAX_STORAGE or offset > MAX_STORAGE)
    return s::nullopt;
  return offset;
}

// Storage association as gfortran checks it (StorageLayout): "Equivalence
// for 'y' does not match ordering of COMMON 'b'", "Inconsistent equivalence
// rules", "Attempt to indirectly overlap COMMON blocks", "invalid extension
// to COMMON", "violates alignment requirements". A unit with a size or offset
// that is not known statically is left to the interpreter.
void Parser::check_storage() {
  if (mUnit.equivalences.empty() or mUnit.body == nullptr) return;
  const Token& at = mUnit.equivalences.front().at;
  StorageLayout layout;
  KeyMap<s::uint32_t> names;
  KeyMap<s::uint32_t> blocks;
  auto id = [&](s::string_view name) -> s::optional<s::uint32_t> {
    if (auto it = find_key(names, name); it != names.end()) return it->second;
    s::optional<long long> size = storage_size(name, at);
    if (not size) return s::nullopt;
    s::uint32_t id = layout.add_name(
        name, static_cast<s::uint64_t>(*size),
        storage_alignment(mSymbols->type_of(name)));
    names.emplace(SymbolTable::key(name), id);
    return id;
  };
  for (const ASTNode* stmt : mUnit.body->stmts) {
    auto* common = dynamic_cast<const Common*>(stmt);
    if (common == nullptr) continue;
    auto [block, inserted] =
        blocks.try_emplace(SymbolTable::key(common->name), 0);
    if (inserted) block->second = layout.add_block(common->name);
    for (s::string_view name : common->variables) {
      s::optional<s::uint32_t> member = id(name);
      if (not member) return;
      layout.add_member(block->second, *member);
    }
  }
  for (const PendingEquivalence& group : mUnit.equivalences) {
    layout.add_group();
    for (const ASTNode* item : group.node->items) {
      s::optional<long long> offset = storage_offset(item, group.at);
      s::optional<s::uint32_t> name = id(item_var(item)->name);
      if (not offset or not name) return;
      layout.add_item(*name, *offset);
    }
  }
  s::optional<StorageLayout::Error> error = layout.lay_out();
  if (error and not error->message.empty())
    this->error(mUnit.equivalences[error->group].at, error->message);
}

// Dispatch on the leading keyword of a statement that yields one node.
s::unique_ptr<ASTNode> Parser::parse_keyword_statement() {
  const Token& first = peek();
  switch (first.type) {
  case TT::PROGRAM: case TT::SUBROUTINE: case TT::FUNCTION:
  case TT::BLOCKDATA:
    error(first, s::string(first.value) +
          " statement inside a program unit (missing END?)");

  case TT::CALL:
    return parse_call();

  case TT::RETURN:
    return parse_return();

  case TT::CONTINUE:
    return parse_continue();

  case TT::STOP: case TT::PAUSE:
    return parse_stop();

  case TT::GOTO:
    return parse_goto();

  case TT::ASSIGN:
    return parse_assign();

  case TT::ENTRY:
    return parse_entry();

  case TT::READ: case TT::WRITE: case TT::PRINT: case TT::OPEN:
  case TT::CLOSE: case TT::INQUIRE: case TT::REWIND: case TT::BACKSPACE:
  case TT::ENDFILE:
    return parse_io_statement();

  case TT::FORMAT:
    return parse_format_stmt();

  case TT::TYPE:
    error(first, "TYPE statement (a DEC extension of PRINT) is not "
          "supported; use PRINT");

  case TT::IDENTIFIER:
    error(first, "unrecognized statement starting with '" +
          s::string(first.value) + "'");

  default:
    if (not is_name(first.type)) unexpected(first);
    unsupported(first);
  }
}

// The statement of a logical IF: any executable statement except DO, a
// block IF statement, END DO, END or another logical IF (an arithmetic IF
// is allowed, as in gfortran).
s::unique_ptr<ASTNode> Parser::parse_consequent() {
  const Token& first = peek();
  if (mPos == mEnd)
    error(first, "logical IF without a statement after its condition");
  switch (classify()) {
  case StmtKind::ASSIGNMENT: {
    s::unique_ptr<ASTNode> node = parse_assignment();
    if (dynamic_cast<StmtFunc*>(node.get()) != nullptr)
      error(first, "statement function definition in a logical IF");
    return node;
  }

  case StmtKind::DO_LOOP:
    error(first, "DO statement not allowed in a logical IF");

  case StmtKind::KEYWORD:
    switch (first.type) {
    case TT::IF: {
      // an arithmetic IF is allowed, another logical IF is not
      ++mPos;
      Expr cond = parse_condition();
      if (not at(TT::INT_LITERAL))
        error(first, "logical IF statement not allowed in a logical IF");
      return parse_arith_if(s::move(cond), first);
    }

    case TT::ELSEIF: case TT::ELSE: case TT::ENDIF: case TT::DO:
    case TT::ENDDO:
      error(first, quoted(first.value) +
            " statement not allowed in a logical IF");

    case TT::IDENTIFIER:
      return parse_keyword_statement();

    default:
      if (not is_executable_keyword(first.type))
        error(first, quoted(first.value) +
              " statement not allowed in a logical IF");
      return parse_keyword_statement();
    }

  default:
    assert(false); // should never get here
  }
  return nullptr;
}

// A statement function dummy shadows the unit's name inside the body: a
// scalar of the name's type, never an intrinsic or array. If the name is a
// procedure of the unit, the dummy has no value (gfortran: "Function 'f'
// requires an argument list").
Parser::NameInfo Parser::resolve(s::string_view name) const {
  auto sym = mSymbols->find(name);
  if (is_stmt_arg(name))
    return NameInfo{mSymbols->type_of(name, sym), false, false, false,
                    sym and sym->get().is_procedure(), false, false};
  if (not sym)
    return NameInfo{mSymbols->implicit_type(name), false, false, false,
                    false, false, true};
  const Symbol& entry = sym->get();
  // gfortran ignores a type statement for an intrinsic name (INTEGER ABS)
  bool may_be_intrinsic = not entry.external and not entry.dummy and
                          not entry.stmt_func and not entry.in_common and
                          not entry.is_param() and not entry.is_array();
  return NameInfo{mSymbols->type_of(name, sym), entry.is_array(),
                  entry.stmt_func, entry.is_param(),
                  entry.external or entry.intrinsic or entry.func_ref or
                  entry.sub_ref,
                  entry.sub_ref, may_be_intrinsic};
}

// The intrinsic a reference NAME(...) calls; looked up only for references
// with an argument list.
s::optional<s::reference_wrapper<const IntrinsicInfo>> Parser::intrinsic_of(
    s::string_view name,
    const NameInfo& info) const
{
  if (not info.may_be_intrinsic) return s::nullopt;
  return find_intrinsic(name);
}

bool Parser::is_stmt_arg(s::string_view name) const {
  for (s::string_view arg : mStmtArgs)
    if (same_name(arg, name)) return true;
  return false;
}

// Assignment or, for NAME(...) = with NAME not an array before the first
// executable statement, a statement function definition.
s::unique_ptr<ASTNode> Parser::parse_assignment() {
  const Token& start = peek();
  s::string_view name = start.value;
  ++mPos;
  check_unit_name(start, "be assigned");
  NameInfo info = resolve(name);
  if (info.param)
    error(start, "PARAMETER '" + s::string(name) + "' cannot be assigned");
  // a function referenced in a statement function body may be defined as a
  // statement function after it (gfortran)
  bool definition = at(TT::LPAREN) and not info.is_array and
                    not group_has_colon(mPos) and not mUnit.executable;
  if (info.stmt_func or (info.procedure and not definition))
    error(start, "'" + s::string(name) + "' is a " +
          (info.stmt_func ? "statement function" : "procedure") +
          ", not a variable");
  if (definition) {
    check_unit_name(start, "be a statement function", true);
    auto sym = mSymbols->find(name);
    if (sym and (sym->get().external or sym->get().intrinsic or
                 sym->get().sub_ref))
      error(start, quoted(name) + " is a procedure, not a statement "
            "function");
    // gfortran: "Unclassifiable statement"
    if (sym and sym->get().is_variable())
      error(start, quoted(name) + " is a variable, not a statement "
            "function or array");
  }
  Expr target = make_var(name, info.type);
  if (not at(TT::LPAREN) or info.is_array or group_has_colon(mPos))
    check_typed(start, info.type,
                mUnit.kind == UK::FUNCTION and
                (same_name(name, mUnit.function) or
                 mUnit.entry_names.contains(SymbolTable::key(name))));
  if (at(TT::LPAREN)) {
    if (info.is_array) {
      target = parse_array_element(name, info.type, info.param);
      if (at(TT::LPAREN)) target = parse_substring(s::move(target));
    } else if (group_has_colon(mPos)) {
      target = parse_substring(s::move(target));
    } else if (definition) {
      // gfortran: "Variable type is UNKNOWN in assignment"
      check_typed(start, info.type, true);
      mExecStmt = false;
      return parse_stmt_func(name, info.type);
    } else {
      error(start, "'" + s::string(name) + "' is not an array (statement "
            "function definition after an executable statement)");
    }
  } else if (not mUnit.do_vars.empty() and
             mUnit.do_vars.contains(SymbolTable::key(name))) {
    error(start, "DO variable " + quoted(name) +
          " cannot be assigned inside its loop");
  }
  const Token& equals = peek();
  expect(TT::EQUALS, "'='");
  note_use(name);
  Expr value = parse_expr();
  // gfortran: "Cannot convert LOGICAL(4) to REAL(4)"
  if (not assignable(target.type, value))
    error(equals, "cannot convert " + operand_text(value) + " to " +
          type_text(target.type));
  check_const_range(value.node.get(), target.type, equals, "assigned");
  auto node = s::make_unique<Assign>(
      target.node.get(), value.node.get(), mLabel);
  target.node.release();
  value.node.release();
  return node;
}

// name ( [dummy {, dummy}] ) = expr, at the '('. The dummies are scalars
// local to the body; it may reference earlier statement functions but not
// itself.
s::unique_ptr<ASTNode> Parser::parse_stmt_func(
    s::string_view name,
    FunType type)
{
  const Token& open = peek();
  s::vector<s::string_view> params = parse_dummy_args(false);
  for (s::string_view p : params) {
    auto sym = mSymbols->find(p);
    if (sym and (sym->get().is_array() or sym->get().stmt_func))
      error(open, "statement function dummy argument '" + s::string(p) +
            "' must not be an array or statement function name");
  }
  for (s::string_view p : params)
    note_untyped(open, p);
  const Token& equals = expect(TT::EQUALS, "'='");
  mStmtArgs = s::move(params);
  mStmtName = name;
  // the body is checked like an executable statement: its names need a
  // type under IMPLICIT NONE, constant zero divisors are errors (gfortran)
  mExecStmt = true;
  Expr value = parse_expr();
  mExecStmt = false;
  params = s::move(mStmtArgs);
  mStmtArgs.clear();
  forget_hidden_bounds();
  mStmtName = {};
  // gfortran: "Cannot convert LOGICAL(4) to REAL(4)", as in an assignment
  if (not assignable(type, value))
    error(equals, "cannot convert " + operand_text(value) + " to " +
          type_text(type));
  auto node = s::make_unique<StmtFunc>(
      name, s::move(params), value.node.get(), type, mLabel);
  value.node.release();
  // later references must not take an intrinsic's type (CHAR(X) = X + 1.0)
  mSymbols->declare(name).stmt_func = true;
  mUnit.stmt_funcs[SymbolTable::key(name)] = node.get();
  return node;
}

// ------------------------------------------------------------------
// expressions, lowest precedence first:
// .EQV./.NEQV. < .OR. < .AND. < .NOT. < relational < // < + - < * / < **
// ------------------------------------------------------------------

// Operator precedence parsing with an explicit stack: mPending holds the
// operators whose right operand is not complete, so only parentheses,
// arguments and subscripts recurse (ADR-045). A leading sign applies to the
// whole term: -2**2 is -(2**2), -A*B is -(A*B). A sign after a binary
// operator is a gfortran extension: A - -B; A**-B**C is A**(-(B**C)), A/-B/C
// is (A/(-B))/C. .NOT. does not repeat (F77 l-factor; gfortran rejects
// .NOT. .NOT. A).
Expr Parser::parse_expr() {
  const Token& first = peek();
  ++mExprDepth;
  const s::size_t base = mPending.size();
  Expr value;
  int level = EQV;  // of the operand expected next
  while (true) {
    bool sign = at(TT::PLUS) or at(TT::MINUS);
    if ((level <= NOT and at(TT::NOT)) or
        (sign and level != MUL and level != POWER)) {
      level = not sign ? RELATION : level == SIGNED_POWER ? POWER : MUL;
      push_operator(nullptr, {}, level);
      continue;
    }
    const Token& start = peek();
    value = parse_primary();
    check_depth(value, start);
    Level next = mPos < mEnd ? binary_operator(peek().type).level : NONE;
    if (mSlashLists > 0 and next == MUL and at_slash_end()) next = NONE;
    while (mPending.size() > base and next < mPending.back().level)
      value = apply_operator(s::move(value));
    if (next == NONE) break;
    // ** is right associative, the others group from the left
    level = next == POWER ? SIGNED_POWER : next + 1;
    if (next == POWER) ++mNesting;
    push_operator(&start, s::move(value), level);
  }
  // once per outermost expression: nested ones are inside it
  if (--mExprDepth == 0 and mExecStmt)
    check_constants(value.node.get(), first, true);
  return value;
}

void Parser::push_operator(const Token* start, Expr left, int level) {
  mPending.push_back(Pending{s::move(left), &tok(mPos++), start, level});
}

// The operation of the last operator of mPending, now that its right operand
// is known.
Expr Parser::apply_operator(Expr right) {
  Pending pending = s::move(mPending.back());
  mPending.pop_back();
  const Token& op_tok = *pending.at;
  Expr& left = pending.left;
  if (left.node == nullptr) {
    if (op_tok.type != TT::NOT) {
      check_sign(op_tok, right);
      FunType type = sign_type(right.type);
      return make_unary(op_tok.type == TT::PLUS ? UOP::POS : UOP::NEG,
                        s::move(right), type);
    }
    // it keeps its operand's kind; gfortran: "Operand of .not. operator at
    // (1) is INTEGER(4)"
    if (non_logical(right))
      error(op_tok, "operand of logical operator '.NOT.' is " +
            operand_text(right));
    FunType type = logical_type(right.type, right.type);
    return make_unary(UOP::NOT, s::move(right), type);
  }
  auto [op, level] = binary_operator(op_tok.type);
  FunType type(TY::LOGICAL);
  if (level < NOT) {
    type = logical_operands(op_tok, op, left, right);
  } else if (level == RELATION) {
    check_comparison(op_tok, op, left, right);
    if (mPos < mEnd and binary_operator(peek().type).level == RELATION)
      error(peek(), "relational operators do not associate; use parentheses");
  } else {
    check_operands(op_tok, left, right, level == CONCAT);
    type = level == CONCAT ? concat_type(left.type, right.type)
                           : arith_type(left.type, right.type);
  }
  Expr out = make_binary(op, s::move(left), s::move(right), type);
  if (level == POWER) {
    --mNesting;
    check_depth(out, *pending.start);
  }
  return out;
}

// ANSI X3.9-1978 6.4: both operands are LOGICAL; gfortran: "Operands of
// logical operator '.and.' at (1) are INTEGER(4)/INTEGER(4)".
FunType Parser::logical_operands(
    const Token& op_tok,
    BOP op,
    const Expr& left,
    const Expr& right) const
{
  if (non_logical(left) or non_logical(right))
    error(op_tok, s::string("operands of logical operator '") +
          operator_name(op) + "' are " + operand_text(left) + "/" +
          operand_text(right));
  return logical_type(left.type, right.type);
}

// gfortran -std=legacy: numeric operands compare with each other (COMPLEX
// only by .EQ. and .NE.), CHARACTER with CHARACTER, LOGICALs not at all
// (.EQV. and .NEQV. do that); a Hollerith operand matches nothing.
void Parser::check_comparison(
    const Token& op_tok,
    BOP op,
    const Expr& left,
    const Expr& right) const
{
  TY l = left.type.type;
  TY r = right.type.type;
  bool hollerith =
      is_hollerith(left.node.get()) or is_hollerith(right.node.get());
  if (not hollerith and (l == TY::UNKNOWN or r == TY::UNKNOWN)) return;
  bool ordering = op != BOP::EQ and op != BOP::NE;
  // gfortran: "Logicals at (1) must be compared with .eqv. instead of
  // .eq." (.neqv. for any other operator)
  if (not hollerith and l == TY::LOGICAL and r == TY::LOGICAL)
    error(op_tok, s::string("LOGICAL operands must be compared with ") +
          (op == BOP::EQ ? ".EQV." : ".NEQV.") + " instead of " +
          operator_name(op));
  if (not hollerith and is_numeric(l) and is_numeric(r)) {
    // gfortran: "COMPLEX quantities cannot be compared at (1)"
    if (ordering and (l == TY::COMPLEX or r == TY::COMPLEX))
      error(op_tok, s::string("COMPLEX operands cannot be compared with ") +
            operator_name(op));
    return;
  }
  if (not hollerith and l == TY::CHARACTER and r == TY::CHARACTER) return;
  // gfortran: "Operands of comparison operator '.eq.' at (1) are
  // CHARACTER(2)/INTEGER(4)"
  error(op_tok, s::string("operands of comparison operator '") +
        operator_name(op) + "' are " + operand_text(left) + "/" +
        operand_text(right));
}

// gfortran: "Operands of binary numeric operator '+' at (1) are
// CHARACTER(2)/INTEGER(4)", "Operands of string concatenation operator at
// (1) are INTEGER(4)/CHARACTER(2)"; a Hollerith constant fits neither.
void Parser::check_operands(
    const Token& op_tok,
    const Expr& left,
    const Expr& right,
    bool concat) const
{
  if (not operand_fits(left, concat) or not operand_fits(right, concat))
    error(op_tok, "operands of operator " + quoted(op_tok.value) + " are " +
          operand_text(left) + "/" + operand_text(right));
}

// gfortran: "Operand of unary numeric operator '-' at (1) is LOGICAL(4)"
void Parser::check_sign(const Token& sign, const Expr& operand) const {
  if (not operand_fits(operand, false))
    error(sign, "operand of unary operator " + quoted(sign.value) + " is " +
          operand_text(operand));
}

// Every nested expression, also a parenthesized one, an argument and a
// subscript, recurses through here. The functions on that path leave errors
// and the parts that do not recurse to functions of their own, which keeps
// their frames small (ADR-045).
Expr Parser::parse_primary() {
  NestingGuard guard(*this, peek(), "expression");
  if (mPos >= mEnd) no_operand();
  skip_char_kind();
  switch (peek().type) {
  case TT::INT_LITERAL: case TT::RL_LITERAL: case TT::DBL_LITERAL:
  case TT::CMPX_LITERAL: case TT::HOLLERITH: case TT::TRUE: case TT::FALSE:
    return parse_literal();

  // a substring of a constant, '(I5)X'(1:4), is Fortran 90 that gfortran
  // -std=legacy accepts
  case TT::CHR_LITERAL: {
    Expr literal = parse_literal();
    if (at(TT::LPAREN) and group_has_colon(mPos))
      return parse_substring(s::move(literal));
    return literal;
  }

  case TT::LBRACKET:
    return parse_constructor();

  case TT::LPAREN: {
    if (tok(mPos + 1).type == TT::SLASH) return parse_constructor();
    ++mPos;
    Expr inner = parse_expr();
    close_paren();
    return inner;
  }

  default:
    if (is_name(peek().type)) return parse_name_ref();
    no_operand();
  }
}

// The current token starts no operand.
void Parser::no_operand() const {
  const Token& t = peek();
  // gfortran -std=legacy: "BOZ literal constant at (1) is neither a DATA
  // statement value nor an actual argument of INT/REAL/DBLE/CMPLX"
  if (t.type == TT::BOZ_LITERAL)
    error(t, "BOZ constant " + s::string(t.value) + " is allowed "
          "only as a DATA value or an argument of INT, REAL, DBLE or CMPLX");
  // (//)
  if (t.type == TT::DSLASH and mPos > 0 and tok(mPos - 1).type == TT::LPAREN)
    empty_constructor(t);
  unexpected(t);
}

// The kind a constant's text names after '_', a number or an INTEGER
// PARAMETER (gfortran: "Missing kind-parameter"); nullopt without a suffix.
s::optional<s::size_t> Parser::literal_kind(
    const Token& at,
    s::string_view text) const
{
  s::size_t bar = text.find('_');
  if (bar == s::string_view::npos) return s::nullopt;
  s::string_view kind = text.substr(bar + 1);
  if (s::isdigit(static_cast<unsigned char>(kind.front())))
    return leading_number(kind);
  auto sym = mSymbols->find(kind);
  s::optional<long long> value;
  if (sym and sym->get().is_param()) value = sym->get().param->int_value;
  if (not value)
    error(at, "kind " + quoted(kind) + " of the constant " + s::string(text) +
          " is not an INTEGER constant");
  return static_cast<s::size_t>(s::max(*value, 0LL));
}

// The kind of the INTEGER constant text without its sign, which must fit
// it (gfortran: "Integer too big for its kind"); after a minus sign
// (negative) also 2**31, the magnitude of the smallest INTEGER*4. Kind 16 is
// not checked.
s::size_t Parser::integer_literal_kind(
    const Token& at,
    s::string_view text,
    bool negative) const
{
  s::size_t kind = literal_kind(at, text).value_or(default_size(TY::INTEGER));
  if (kind == 16) return kind;
  if (not sized_type(TY::INTEGER, kind))
    error(at, "invalid kind " + s::to_string(kind) + " of the constant " +
          s::string(text));
  if (leading_number(text) > (~0ULL >> (65 - 8 * kind)) + negative)
    error(at, "integer constant " + s::string(text) +
          " is too big for INTEGER*" + s::to_string(kind));
  return kind;
}

// The type of the REAL constant text, which must fit it (gfortran: "Real
// constant overflows its kind"; HUGE(1.0) is 3.4028235E38, a product past it
// is accepted as infinity).
FunType Parser::real_literal_type(
    const Token& at,
    s::string_view text) const
{
  s::optional<s::size_t> suffix = literal_kind(at, text);
  s::string_view digits = text.substr(0, text.find('_'));
  bool dbl = digits.find_first_of("dD") != s::string_view::npos;
  // gfortran: "Real number at (1) has a 'd' exponent and an explicit kind"
  if (dbl and suffix)
    error(at, "real constant " + s::string(text) + " has a D exponent and "
          "a kind");
  s::size_t kind = suffix.value_or(default_size(dbl ? TY::DOUBLE : TY::REAL));
  s::optional<FunType> type = sized_type(TY::REAL, kind);
  if (not type)
    error(at, "invalid kind " + s::to_string(kind) + " of the constant " +
          s::string(text));
  double d = real_text(text);
  if (kind < 16 and s::isinf(kind == 4 ? to_float(d) : d))
    error(at, "real constant " + s::string(text) + " overflows " +
          type_text(*type));
  return *type;
}

// Skips the kind prefix of a character constant, 1_'A' or K_'A'; kind 4,
// gfortran's CHARACTER(KIND=4), is CHARACTER*1 here too, as in CHAR(65, 4).
bool Parser::skip_char_kind() {
  const Token& t = peek();
  if (mPos + 1 >= mEnd or tok(mPos + 1).type != TT::CHR_LITERAL or
      t.value.size() < 2 or t.value.back() != '_' or
      (t.type != TT::INT_LITERAL and not is_name(t.type)))
    return false;
  s::string_view text = t.value.substr(0, t.value.size() - 1);
  s::optional<long long> kind;
  if (t.type == TT::INT_LITERAL) {
    kind = leading_number(text);
  } else if (auto sym = mSymbols->find(text); sym and sym->get().is_param()) {
    kind = sym->get().param->int_value;
  }
  if (not kind or (*kind != 1 and *kind != 4))
    error(t, "invalid kind " + s::string(text) + " of a character constant");
  ++mPos;
  return true;
}

// An INTEGER part of a complex constant: blanks, [sign], digits.
void Parser::check_integer_part(const Token& at, s::string_view part) const {
  s::string text = SymbolTable::key(part);
  bool sign = text.front() == '-' or text.front() == '+';
  integer_literal_kind(at, s::string_view(text).substr(sign ? 1 : 0),
                       text.front() == '-');
}

// The constant at the current token; negative after the minus sign of a DATA
// value.
Expr Parser::parse_literal(bool negative) {
  const Token& t = peek();
  FunType type(TY::UNKNOWN);
  switch (t.type) {
  case TT::INT_LITERAL: {
    s::size_t kind = integer_literal_kind(t, t.value, negative);
    if (kind == 16)
      error(t, "unsupported kind 16 of the constant " + s::string(t.value));
    type = FunType(TY::INTEGER, kind);
  }

  break; case TT::RL_LITERAL: case TT::DBL_LITERAL:
    type = real_literal_type(t, t.value);

  // gfortran gives a complex constant the larger kind of its REAL parts:
  // (1D0, 2.0) is COMPLEX*16, (1, 2_8) COMPLEX
  break; case TT::CMPX_LITERAL: {
    s::string_view text = t.value.substr(1, t.value.size() - 2);
    s::size_t comma = text.find(',');
    s::size_t size = default_size(TY::REAL);
    for (s::string_view part : {text.substr(0, comma),
                                text.substr(comma + 1)}) {
      if (part.substr(0, part.find('_')).find_first_of(".eEdD") !=
          s::string_view::npos)
        size = s::max(size, real_literal_type(t, part).size);
      else
        check_integer_part(t, part);
    }
    type = FunType(TY::COMPLEX, 2 * size);
  }

  break; case TT::CHR_LITERAL:
    type = FunType(TY::CHARACTER, char_literal_length(t.value));

  break; case TT::HOLLERITH:
    type = FunType(TY::CHARACTER, leading_number(t.value));

  // typeless in gfortran; INTEGER is what INT, REAL, DBLE and CMPLX accept
  break; case TT::BOZ_LITERAL:
    type = FunType(TY::INTEGER);

  break; case TT::TRUE: case TT::FALSE: {
    s::size_t kind =
        literal_kind(t, t.value).value_or(default_size(TY::LOGICAL));
    s::optional<FunType> sized = sized_type(TY::LOGICAL, kind);
    if (not sized)
      error(t, "invalid kind " + s::to_string(kind) + " of the constant " +
            s::string(t.value));
    type = *sized;
  }

  break; default:
    unexpected(t);
  }
  ++mPos;
  return Expr{s::make_unique<Lit>(type, t.value), type};
}

// NAME is an array element if NAME is a declared array, a substring if its
// parenthesized group holds a top-level ':', otherwise a function reference.
Expr Parser::parse_name_ref() {
  const Token& name = tok(mPos++);
  if (not at(TT::LPAREN)) return bare_name(name);
  NameInfo info = check_name_ref(name);
  if (info.is_array) {
    Expr element = parse_array_element(name.value, info.type, info.param);
    if (at(TT::LPAREN) and group_has_colon(mPos))
      return parse_substring(s::move(element));
    return element;
  }
  if (group_has_colon(mPos))
    return parse_substring(make_var(name.value, info.type));
  return parse_function_ref(name, info);
}

// A name without parentheses: a variable or, as an actual argument, also a
// procedure.
Expr Parser::bare_name(const Token& name_tok) {
  s::string_view name = name_tok.value;
  BareArg bare = mBareArg;
  if (bare == BareArg::EXTERNAL) {
    // gfortran: "Function 'f' requires an argument list"
    auto sym = mSymbols->find(name);
    if (sym and sym->get().external and not sym->get().typed and
        not sym->get().func_ref and not sym->get().sub_ref and
        not is_stmt_arg(name))
      check_typed(name_tok, mSymbols->type_of(name, sym), true);
    else
      bare = BareArg::VALUE;
  }
  bool direct_arg = bare == BareArg::PROCEDURE or bare == BareArg::EXTERNAL;
  mBareArg = BareArg::NONE;
  // a SUBROUTINE may pass itself as an actual argument (gfortran)
  if (not direct_arg or mUnit.kind != UK::SUBROUTINE)
    check_unit_name(name_tok, "be used in an expression");
  NameInfo info = resolve(name);
  FunType type = info.type;
  if (info.param and info.is_array) ++mConstantArrays;
  if (info.is_array or
      ((not mExecStmt or not mStmtName.empty()) and not is_stmt_arg(name)))
    ++mArrays;
  if (not direct_arg) {
    check_not_subroutine(name_tok, info);
    if (info.procedure or info.stmt_func)
      error(name_tok, "procedure '" + s::string(name) +
            "' requires an argument list");
    if (bare == BareArg::VALUE) note_value_arg(name);
    else note_use(name);
    check_typed(name_tok, type);
    return make_var(name, type);
  }
  // gfortran: "Statement function 'sf' is not allowed as an actual
  // argument", "Function 'f' requires an argument list"
  if (info.stmt_func)
    error(name_tok, "statement function '" + s::string(name) +
          "' is not allowed as an actual argument");
  note_arg_use(name);
  note_passed(name_tok, info);
  // a procedure passed by name needs no type (EXTERNAL F, CALL S(F)); a
  // later CALL or reference may make it one
  if (info.procedure or same_name(name, mUnit.name))
    return make_var(name, type);
  if (is_stmt_arg(name))
    check_typed(name_tok, type);
  else if (mExecStmt and mUnit.implicit_none and type.type == TY::UNKNOWN)
    mUnit.deferred.push_back(Deferred{&name_tok, name, DK::UNTYPED_ARG});
  return make_var(name, type);
}

// What the name before a '(' in an expression is.
Parser::NameInfo Parser::check_name_ref(const Token& name) {
  check_unit_name(name, "be used in an expression");
  NameInfo info = resolve(name.value);
  check_not_subroutine(name, info);
  if (info.is_array or group_has_colon(mPos)) {
    note_use(name.value);
    check_typed(name, info.type);
  }
  return info;
}

Expr Parser::parse_function_ref(const Token& name, const NameInfo& info) {
  auto intrinsic = check_function(name, info);
  ArgRules rules;
  if (intrinsic) {
    const IntrinsicInfo& function = *intrinsic;
    rules = ArgRules{array_dummies(name.value), boz_arguments(name.value),
                     function.bare_arg, true, function.max_args == MANY_ARGS};
    // SPREAD and TRANSFER make arrays of scalars
    if (not rules.dummies.empty()) ++mArrays;
  }
  return function_ref(name, info, intrinsic, parse_arg_list(name, rules));
}

// The checks of a function reference before its arguments; the intrinsic it
// names, if any.
s::optional<s::reference_wrapper<const IntrinsicInfo>> Parser::check_function(
    const Token& name_tok,
    const NameInfo& info)
{
  s::string_view name = name_tok.value;
  if (not mStmtName.empty() and
      same_name(name, mStmtName) and
      not is_stmt_arg(name))
    error(name_tok, "statement function '" + s::string(name) +
          "' references itself");
  // gfortran: "Invalid use of statement function argument at (1)"
  if (is_stmt_arg(name))
    error(name_tok, "statement function dummy argument " + quoted(name) +
          " cannot be referenced as a function");
  if (not info.stmt_func) check_recursion(name_tok);
  check_function_ref(name_tok);
  auto intrinsic = any_intrinsic_of(name, info);
  Symbol& sym = mSymbols->declare(name);
  if (not sym.overloaded) {
    if (intrinsic) check_passed(name_tok, intrinsic);
    else check_typed(name_tok, info.type, true);
  }
  if (not intrinsic and not info.stmt_func) {
    note_call(name_tok);
    if (info.type.varlen and not sym.explicit_length)
      mUnit.deferred.push_back(
          Deferred{&name_tok, name, DK::ASSUMED_FUNCTION});
  }
  sym.func_ref = true;
  return intrinsic;
}

// The reference to the function name with args.
Expr Parser::function_ref(
    const Token& name,
    NameInfo info,
    s::optional<s::reference_wrapper<const IntrinsicInfo>> intrinsic,
    s::vector<Expr> args)
{
  int depth = 0;
  for (const Expr& arg : args)
    depth = s::max(depth, arg.depth + 1);
  bool overloaded = mSymbols->declare(name.value).overloaded;
  if (overloaded) info.type = FunType(TY::UNKNOWN);
  if (info.stmt_func) check_stmt_func_args(name, args);
  FunType type = call_type(name, info, intrinsic, args);
  if (not intrinsic and not info.stmt_func and not overloaded)
    add_global_ref(name, type, false, false);
  return Expr{
    s::make_unique<Call>(name.value, release_all(s::move(args)), type),
    type,
    depth,
  };
}

// The actual arguments of a statement function reference match its dummies
// in number and type, kind included (gfortran: "Type mismatch in argument
// 'x' at (1); passed INTEGER(4) to REAL(4)"); a Hollerith constant matches
// any dummy, a CHARACTER value one of any length; an array none.
void Parser::check_stmt_func_args(
    const Token& name,
    const s::vector<Expr>& args) const
{
  auto it = mUnit.stmt_funcs.find(SymbolTable::key(name.value));
  if (it == mUnit.stmt_funcs.end()) return;
  const s::vector<s::string_view>& dummies = it->second->parameters;
  if (args.size() > dummies.size())
    error(name, "more actual than formal arguments in reference to "
          "statement function " + quoted(name.value));
  if (args.size() < dummies.size())
    error(name, "missing actual argument for argument " +
          quoted(dummies[args.size()]) + " of statement function " +
          quoted(name.value));
  for (s::size_t i = 0; i < args.size(); ++i) {
    // gfortran: "Rank mismatch in argument 'x' at (1) (scalar and rank-1)"
    if (auto* v = dynamic_cast<const Var*>(args[i].node.get());
        v != nullptr and resolve(v->name).is_array)
      error(name, "rank mismatch in argument " + quoted(dummies[i]) +
            " of statement function " + quoted(name.value) +
            ": passed the array " + quoted(v->name) + " to a scalar");
    check_no_section(args[i].node.get(), name, "argument " +
                     quoted(dummies[i]) + " of statement function " +
                     quoted(name.value));
    FunType dummy = mSymbols->type_of(dummies[i]);
    FunType actual = args[i].type;
    if (dummy.type == TY::UNKNOWN or actual.type == TY::UNKNOWN or
        is_hollerith(args[i].node.get()))
      continue;
    if (dummy.type == actual.type and
        (dummy.type == TY::CHARACTER or dummy.size == actual.size))
      continue;
    error(name, "type mismatch in argument " + quoted(dummies[i]) +
          " of statement function " + quoted(name.value) + ": passed " +
          type_text(actual) + " to " + type_text(dummy));
  }
}

// An intrinsic's result type follows from its arguments (ABS(I2) is
// INTEGER*2), or from its KIND argument; any other function has the type
// of its name.
FunType Parser::call_type(
    const Token& name,
    const NameInfo& info,
    s::optional<s::reference_wrapper<const IntrinsicInfo>> intrinsic,
    const s::vector<Expr>& args) const
{
  if (not intrinsic) return info.type;
  const IntrinsicInfo& in = *intrinsic;
  // gfortran: "Too many arguments in call to 'ifix'", "Missing actual
  // argument 'p' in call to 'mod'", "Intrinsic 'max' must have at least
  // two arguments"
  if (args.size() > in.max_args)
    error(name, "too many arguments in call to " + quoted(name.value));
  // an argument omitted before KIND= has no node (INDEX('AB', KIND=8))
  if (args.size() < in.min_args or
      s::any_of(args.begin(), args.begin() + in.min_args,
                [](const Expr& arg) { return arg.node == nullptr; }))
    error(name, in.max_args == MANY_ARGS
        ? "intrinsic " + quoted(name.value) + " must have at least two "
          "arguments"
        : "missing actual argument in call to " + quoted(name.value));
  // the KIND argument sizes the result instead of typing it
  s::size_t kind = in.kind_index;
  s::size_t typed = kind != 0 ? s::min(args.size(), kind) : args.size();
  check_intrinsic_args(name, in, args, typed);
  s::vector<FunType> types;
  types.reserve(typed);
  for (s::size_t i = 0; i < typed; ++i)
    types.push_back(is_hollerith(args[i].node.get()) ? FunType(TY::UNKNOWN)
                                                     : args[i].type);
  // IAND(Z'F', J) has the type of J
  if (typed > 1 and is_boz(args[0].node.get())) types[0] = types[1];
  if (not same_type_args(in, types))
    error(name, "arguments of " + s::string(name.value) +
          " must have the same type");
  FunType result = intrinsic_result(in, types);
  // COUNT(L, DIM=1) and MAXLOC(A, 1, BACK=B) have none
  if (kind != 0 and kind < args.size() and args[kind].node != nullptr)
    result = kind_result(name, args[kind],
                         in.rule == IR::FIXED ? in.fixed.type : TY::REAL,
                         result);
  return declared_differs(name, info, in, result, args)
      ? FunType(TY::UNKNOWN) : result;
}

// REAL*8 RAND: gfortran gives the first reference in the unit the declared
// type and the later ones the intrinsic's own. 1.0 + CHAR(I) is valid with
// INTEGER CHAR, as with every intrinsic of CHARACTER type. The order is not
// modelled: such a reference is UNKNOWN, unless its arguments are constant
// and it is folded, by the intrinsic's own type (not CHAR(65), which gfortran
// adds to 1.0 as well).
bool Parser::declared_differs(
    const Token& name,
    const NameInfo& info,
    const IntrinsicInfo& in,
    FunType own,
    const s::vector<Expr>& args) const
{
  auto sym = mSymbols->find(name.value);
  if (not sym or not sym->get().typed) return false;
  FunType declared = sym->get().type;
  if (own.type == TY::CHARACTER) return declared.type != TY::CHARACTER;
  if (not in.declarable or same_type(declared, own)) return false;
  return not intrinsic_of(name.value, info) or
         s::any_of(args.begin(), args.end(), [&](const Expr& arg) {
           return arg.node != nullptr and
                  non_constant(arg.node.get()) != nullptr;
         });
}

// The first typed arguments of an intrinsic reference fit its domains and
// kind, as gfortran checks them: "'x' argument of 'sqrt' intrinsic must be
// REAL or COMPLEX", "In call to 'iabs', type mismatch in argument 'a'; pass
// 'INTEGER(2)' to 'INTEGER(4)'", "'array' argument of 'size' intrinsic must
// be an array". A Hollerith constant fits only an argument of any type;
// UNKNOWN and BOZ arguments (boz_arguments) stay silent.
void Parser::check_intrinsic_args(
    const Token& name,
    const IntrinsicInfo& in,
    const s::vector<Expr>& args,
    s::size_t typed) const
{
  s::string intrinsic(name.value);
  s::size_t checked = s::min<s::size_t>(typed, in.checked);
  for (s::size_t i = 0; i < checked; ++i) {
    FunType type = args[i].type;
    bool hollerith = is_hollerith(args[i].node.get());
    if (type.type == TY::UNKNOWN or is_boz(args[i].node.get()) or
        accepts_any(in, i, typed) or
        (not hollerith and intrinsic_accepts(in, type, i, typed)))
      continue;
    s::string which = checked == 1 ? "argument"
                                       : "argument " + s::to_string(i + 1);
    error(name, which + " of " + intrinsic + " must be " +
          intrinsic_domain_text(in, i, typed) + ", not " +
          (hollerith ? s::string("HOLLERITH") : type_text(type)));
  }
  if (in.array and typed > 0 and known_scalar(args[0].node.get()))
    error(name, "argument of " + intrinsic + " must be an array");
  // gfortran: "'b' argument of 'sign' intrinsic must be the same type and
  // kind as 'a'"; the lengths of MERGE('A', 'BC', L) are not compared
  for (s::size_t i = 1; i < s::min<s::size_t>(checked, in.same_kind); ++i) {
    FunType a = args[0].type;
    FunType b = args[i].type;
    if (a.type != TY::UNKNOWN and b.type != TY::UNKNOWN and
        not is_boz(args[0].node.get()) and not is_boz(args[i].node.get()) and
        not is_hollerith(args[0].node.get()) and
        not is_hollerith(args[i].node.get()) and
        (a.type != b.type or
         (a.size != b.size and a.type != TY::CHARACTER)))
      error(name, "arguments of " + intrinsic +
            " must have the same type and kind");
  }
  s::string key = SymbolTable::key(name.value);
  // gfortran: "'y' argument of 'cmplx' intrinsic must not be present if
  // 'x' is COMPLEX"
  if ((key == "CMPLX" or key == "DCMPLX") and typed > 1 and
      args[1].node != nullptr and args[0].type.type == TY::COMPLEX)
    error(name, "a second argument of " + intrinsic +
          " is not allowed when the first is COMPLEX");
  // gfortran: "Argument of ICHAR must be of length one", for a variable, a
  // substring or a constant expression only (ICHAR(F(1)) is accepted)
  if ((key == "ICHAR" or key == "IACHAR") and not args.empty() and
      args[0].type.type == TY::CHARACTER and not args[0].type.varlen and
      args[0].type.size != 1) {
    const ASTNode* arg = args[0].node.get();
    if ((dynamic_cast<const Call*>(arg) == nullptr and
         dynamic_cast<const BinaryOp*>(arg) == nullptr) or
        non_constant(arg) == nullptr)
      error(name, "argument of " + intrinsic + " must be of length one");
  }
}

// node is no array whatever follows: a constant, or in an executable
// statement an expression of scalar names. A specification statement or
// statement function may name an array dimensioned later (gfortran accepts
// DIMENSION B(SIZE(A)), A(3)), and a function reference may be elemental.
bool Parser::known_scalar(const ASTNode* node) const {
  if (dynamic_cast<const Lit*>(node) != nullptr) return true;
  if (auto* v = dynamic_cast<const Var*>(node)) {
    if (is_stmt_arg(v->name)) return true;
    return mExecStmt and mStmtName.empty() and
           not mSymbols->is_array(v->name);
  }
  if (auto* u = dynamic_cast<const UnaryOp*>(node))
    return known_scalar(u->expr);
  if (auto* sub = dynamic_cast<const Substring*>(node))
    return known_scalar(sub->target);
  // an array subscript makes an array: A(K) with DIMENSION K(2)
  if (auto* e = dynamic_cast<const Indexing*>(node))
    return s::all_of(e->indexes->indexes.begin(), e->indexes->indexes.end(),
                     [&](const ASTNode* i) { return known_scalar(i); });
  if (dynamic_cast<const BinaryOp*>(node) == nullptr) return false;
  return fold_left_chain(
      node, [](const BinaryOp&) { return true; },
      [&](const ASTNode* n) { return known_scalar(n); },
      [&](const BinaryOp& b, bool left) {
        return left and known_scalar(b.right);
      });
}

// A KIND argument sizes the result: INT(Z'100000001', 8) is INTEGER*8,
// REAL(1, 8) DOUBLE PRECISION, CMPLX(X, Y, 8) COMPLEX*16 (gfortran). It
// must be a constant; the result of one that is not folded (TRANSFER) is
// UNKNOWN, and the interpreter finds its kind.
FunType Parser::kind_result(
    const Token& name,
    const Expr& kind,
    TY type,
    FunType result) const
{
  s::string intrinsic(name.value);
  // gfortran: "'kind' argument of 'int' intrinsic at (1) must be INTEGER"
  if (kind.type.type != TY::INTEGER and kind.type.type != TY::UNKNOWN)
    error(name, "KIND argument of " + intrinsic + " must be INTEGER, not " +
          type_text(kind.type));
  if (const ASTNode* bad = not_constant(kind.node.get(), name)) {
    if (uses_arrays(*kind.node))
      error(name, "KIND argument of " + intrinsic + ": " +
            non_constant_reason(bad));
    error(name, "KIND argument of " + intrinsic + " must be a constant");
  }
  s::optional<long long> k = const_int(kind.node.get(), name);
  if (not k) return FunType(TY::UNKNOWN);
  // CHAR(65, 1), and gfortran's CHARACTER(KIND=4), here CHARACTER*1 too
  if (type == TY::CHARACTER and (*k == 1 or *k == 4)) return result;
  // gfortran also has INTEGER*16, unsupported like its declaration
  if (type == TY::INTEGER and *k == 16)
    error(name, "unsupported kind INTEGER*16 in " + intrinsic);
  s::size_t factor = type == TY::COMPLEX ? 2 : 1;
  s::optional<FunType> sized =
      *k > 0 ? sized_type(type, factor * static_cast<s::size_t>(*k))
             : s::nullopt;
  if (not sized)
    error(name, "invalid kind " + s::to_string(*k) + " for " +
          type_keyword(type) + " in " + intrinsic);
  return *sized;
}

Expr Parser::parse_array_element(
    s::string_view name,
    FunType type,
    bool constant)
{
  expect(TT::LPAREN, "'('");
  s::vector<s::unique_ptr<ASTNode>> indexes;
  int depth = 0;
  s::size_t arrays = mArrays;
  s::size_t constants = mConstantArrays;
  do {
    Expr index = parse_subscript();
    depth = s::max(depth, index.depth + 1);
    indexes.push_back(s::move(index.node));
  } while (accept(TT::COMMA));
  expect(TT::RPAREN, "')'");
  auto var = s::make_unique<Var>(name, type);
  auto list = s::make_unique<IndexList>(release_all(s::move(indexes)));
  auto node = s::make_unique<Indexing>(var.get(), list.get(), type);
  node->constant = constant;
  node->arrays = mArrays != arrays;
  node->constructs = constant or mConstantArrays != constants;
  // one with a vector subscript has been counted with that
  if (has_triplet(*node)) {
    ++mArrays;
    if (constant) ++mConstantArrays;
  }
  var.release();
  list.release();
  return Expr{s::move(node), type, depth};
}

// An expression, or [first] : [last] [: step] of a section.
Expr Parser::parse_subscript() {
  Expr first;
  if (not at(TT::COLON)) first = parse_expr();
  if (not accept(TT::COLON)) return first;
  auto ends = [this] { return at(TT::COMMA) or at(TT::RPAREN); };
  Expr last;
  if (not ends() and not at(TT::COLON)) last = parse_expr();
  Expr step;
  if (accept(TT::COLON)) {
    // gfortran: "Expected array subscript stride at (1)"
    if (ends()) error(peek(), "expected the stride of an array section");
    step = parse_expr();
  }
  int depth = s::max(first.depth, s::max(last.depth, step.depth)) + 1;
  auto node = s::make_unique<Triplet>(
      first.node.get(), last.node.get(), step.node.get());
  first.node.release();
  last.node.release();
  step.node.release();
  return Expr{s::move(node), FunType(TY::UNKNOWN), depth};
}

// node is no section: what, "UNIT", must be a scalar.
void Parser::check_no_section(
    const ASTNode* node,
    const Token& at,
    s::string_view what) const
{
  if (is_section(node))
    error(at, s::string(what) + " must be a scalar, not an array section");
}

// target ( [first] : [last] )
Expr Parser::parse_substring(Expr target, bool unchecked) {
  const Token& open = peek();
  expect(TT::LPAREN, "'('");
  Expr first;
  if (not at(TT::COLON)) first = parse_expr();
  check_index(first, open, "start");
  expect(TT::COLON, "':'");
  Expr last;
  if (not at(TT::RPAREN)) last = parse_expr();
  check_index(last, open, "end");
  close_paren();
  return make_substring(
      open, s::move(target), s::move(first), s::move(last), unchecked);
}

// gfortran: "Substring end index at (1) must be of type INTEGER"
void Parser::check_index(
    const Expr& index,
    const Token& open,
    const char* which) const
{
  TY type = index.type.type;
  if (type != TY::INTEGER and type != TY::UNKNOWN)
    error(open, s::string("substring ") + which + " index must be INTEGER, "
          "not " + type_text(index.type));
}

// The substring is typed with the length its bounds give when they are
// constant, else CHARACTER*(*).
Expr Parser::make_substring(
    const Token& open,
    Expr target,
    Expr first,
    Expr last,
    bool unchecked) const
{
  FunType type(TY::CHARACTER, VT::VARLEN);
  int depth = s::max(target.depth, s::max(first.depth, last.depth)) + 1;
  auto node = s::make_unique<Substring>(
      target.node.get(), first.node.get(), last.node.get(), type);
  target.node.release();
  first.node.release();
  last.node.release();
  if (not unchecked) {
    auto [from, to] = check_substring(*node, target.type, open, false);
    if (from and to)
      if (s::optional<long long> length = extent(*from, *to))
        type = FunType(TY::CHARACTER, static_cast<s::size_t>(*length));
    node->rtype = type;
  }
  return Expr{s::move(node), type, depth};
}

// A substring of a value of type whole, which must be CHARACTER. Constant
// bounds of a nonempty substring must lie in a target of fixed length
// (gfortran: "Substring start index at (1) is less than one", "Substring
// end index at (1) exceeds the string length"); an EQUIVALENCE item must
// not be empty ("Substring at (1) has length zero").
Parser::SubstringBounds Parser::check_substring(
    const Substring& sub,
    FunType whole,
    const Token& at,
    bool equivalence) const
{
  if (whole.type == TY::UNKNOWN) return {};
  if (whole.type != TY::CHARACTER)
    error(at, "substring of a non-CHARACTER value");
  s::optional<long long> size;
  if (not whole.varlen) size = static_cast<long long>(whole.size);
  s::optional<long long> from = sub.first ? const_int(sub.first, at) : 1;
  s::optional<long long> to = sub.last ? const_int(sub.last, at) : size;
  SubstringBounds bounds{from, to};
  if (not from or not to) return bounds;
  if (*from > *to) {
    if (equivalence)
      error(at, "substring of length zero in EQUIVALENCE");
    return bounds;
  }
  if (*from < 1)
    error(at, "substring start index " + s::to_string(*from) +
          " is less than one");
  if (size and *to > *size)
    error(at, "substring end index " + s::to_string(*to) +
          " exceeds the length " + s::to_string(*size) + " of the string");
  return bounds;
}

// ( [arg {, arg}] ) with arg an expression, or *label (an alternate return
// argument) when rules allow it, of a reference to or CALL of name.
// A BOZ constant may stand alone as one of the first arguments (INT, REAL,
// DBLE: 1, CMPLX: 2; not a KIND argument, ADR-041).
// keyword=arg (Fortran 90) may end the list of an intrinsic: it goes to its
// place, optional arguments omitted before it (CMPLX(X, KIND=8)) stay without
// a node (ADR-062). rules.bare says what an argument that is a bare name may
// be: most intrinsics take no procedure (gfortran: "'x' argument of 'sin'
// intrinsic at (1) must be REAL").
s::vector<Expr> Parser::parse_arg_list(
    const Token& name,
    const ArgRules& rules)
{
  s::vector<Expr> args;
  s::size_t positional = 0;     // arguments before the first keyword
  s::vector<const Token*> keywords;     // of MAX and its like
  bool keyword = false;
  bool stmt_func = resolve(name.value).stmt_func;
  bool bounds = same_name(name.value, "LBOUND") or
                same_name(name.value, "UBOUND");
  bool matrix = same_name(name.value, "MATMUL") or
                same_name(name.value, "TRANSPOSE");
  expect(TT::LPAREN, "'('");
  if (accept(TT::RPAREN)) return args;
  do {
    const Token& first = peek();
    bool after_keyword = keyword;
    keyword = mPos < mEnd and is_name(first.type) and
              tok(mPos + 1).type == TT::EQUALS;
    // gfortran: "Missing keyword name in actual argument list", "Keyword
    // argument requires explicit interface for procedure 'f'"
    if (after_keyword and not keyword)
      error(first, "argument without a keyword after one with a keyword in "
            "call to " + quoted(name.value));
    if (keyword and not rules.intrinsic)
      error(first, "keyword argument " + quoted(first.value) + " of " +
            quoted(name.value) + " is not supported (only those of intrinsic "
            "procedures)");
    s::optional<s::size_t> place;
    if (not keyword) {
      ++positional;
    } else if (rules.many) {
      keywords.push_back(&first);
      mPos += 2;
    } else {
      place = begin_keyword_arg(name, args, rules.dummies);
    }
    TT type = mPos < mEnd ? peek().type : TT::NEWLINE;
    TT after = tok(mPos + 1).type;
    bool alone = after == TT::COMMA or after == TT::RPAREN;
    if (alone and is_name(type)) mBareArg = rules.bare;
    bool parens = type == TT::LPAREN;
    Expr arg;
    if (not keyword and type == TT::STAR)
      arg = parse_alternate_return(rules.alt_returns);
    else if (type == TT::BOZ_LITERAL and alone and
             place.value_or(args.size()) < rules.boz)
      arg = parse_literal();
    else
      arg = parse_expr();
    // only parentheses around all of it leave a variable's node; LBOUND((A), 1)
    // is 1, whatever the bounds of A. In the arguments of MATMUL, those of
    // TRANSPOSE there too, they decide the order in which gfortran adds, also
    // around a function
    bool variable = is_variable_node(arg.node.get());
    if (parens and not stmt_func and
        ((variable and (rules.bare == BareArg::PROCEDURE or
                        ((args.empty() or place == 0) and bounds))) or
         (matrix and (variable or
                      dynamic_cast<const Call*>(arg.node.get()) != nullptr))))
      arg = make_unary(UOP::PAREN, s::move(arg), arg.type);
    if (place) args[*place] = s::move(arg);
    else args.push_back(s::move(arg));
  } while (accept(TT::COMMA));
  close_paren();
  place_mask(args, positional, rules.dummies);
  if (keyword and rules.many)
    check_extreme_keywords(name, positional, keywords);
  // ATAN(X=X) has one argument, ATAN(X=X, Y=Y) two; there is no ATAN(Y=Y)
  if (keyword and rules.dummies.empty() and args[0].node == nullptr and
      args.size() == 2 and
      (same_name(name.value, "ATAN") or same_name(name.value, "ATAND") or
       same_name(name.value, "ATANPI")))
    args.erase(args.begin());
  else if (keyword and positional == 0 and args.size() == 1 and
           argument_place(name.value, "X") == 1)
    error(name, "missing actual argument in call to " + quoted(name.value));
  return args;
}

// The keywords of MAX and its like, which stand after positional arguments:
// A1, A2 and so on in any order, which need not be complete (gfortran:
// "Unknown argument 'a03' at (1) to intrinsic max", "Duplicate argument 'a1'",
// "Missing 'a2' argument to the max intrinsic"). The arguments stay in the
// order in which they were written, in which gfortran evaluates them.
void Parser::check_extreme_keywords(
    const Token& name,
    s::size_t positional,
    const s::vector<const Token*>& keywords) const
{
  uset<s::string> seen;
  for (const Token* keyword : keywords) {
    s::string key = SymbolTable::key(keyword->value);
    s::string_view digits = s::string_view(key).substr(1);
    if (key[0] != 'A' or digits.empty() or digits[0] == '0' or
        digits.find_first_not_of("0123456789") != s::string_view::npos)
      error(*keyword, quoted(name.value) + " has no argument " +
            quoted(keyword->value));
    // no list has 10**9 arguments
    if ((digits.size() < 10 and leading_number(digits) <= positional) or
        not seen.insert(key).second)
      error(*keyword, "the argument " + quoted(keyword->value) + " of " +
            quoted(name.value) + " is given twice");
  }
  for (s::size_t i = positional; i < 2; ++i)
    if (s::string key = "A" + s::to_string(i + 1); not seen.contains(key))
      error(name, "missing argument " + quoted(key) + " in call to " +
            quoted(name.value));
}

// SUM(A, L) is SUM(A, MASK=L), if no other mask is given.
void Parser::place_mask(
    s::vector<Expr>& args,
    s::size_t positional,
    s::span<const DummyInfo> dummies)
{
  for (s::size_t i = 1; i < positional and i + 1 < dummies.size(); ++i) {
    if (dummies[i].name != "DIM" or dummies[i + 1].name != "MASK" or
        args[i].type.type != TY::LOGICAL)
      continue;
    if (args.size() == i + 1) args.emplace_back();
    if (args[i + 1].node == nullptr)
      args[i + 1] = s::exchange(args[i], Expr{});
  }
}

// At keyword= in the arguments args of name, whose dummies have keywords: skips
// it and returns the place of the argument. Those omitted before it have no
// node.
s::size_t Parser::begin_keyword_arg(
    const Token& name,
    s::vector<Expr>& args,
    s::span<const DummyInfo> dummies)
{
  const Token& arg = peek();
  s::optional<s::size_t> place;
  if (dummies.empty()) place = argument_place(name.value, arg.value);
  for (s::size_t i = 0; i < dummies.size(); ++i)
    if (same_name(dummies[i].name, arg.value)) place = i;
  // gfortran: "Cannot find keyword named 'foo' in call to 'random_seed'",
  // "Argument 'size' appears twice in call to 'random_seed'"
  if (not place)
    error(arg, quoted(name.value) + " has no argument " + quoted(arg.value));
  if (*place < args.size() and args[*place].node != nullptr)
    error(arg, "the argument " + quoted(arg.value) + " of " +
          quoted(name.value) + " is given twice");
  if (args.size() <= *place) args.resize(*place + 1);
  mPos += 2;
  return *place;
}

// *label in the arguments of a CALL (allowed)
Expr Parser::parse_alternate_return(bool allowed) {
  if (not allowed)
    error(peek(), "alternate return argument '*' is allowed only in a "
          "CALL statement");
  ++mPos;
  auto node = s::make_unique<AltReturn>(parse_label_ref(LR::BRANCH));
  return Expr{s::move(node), FunType(TY::VOID)};
}

} // namespace f77i
