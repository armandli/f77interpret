#include <lexer.h>

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>
#include <utility>

#include <exception.h>
#include <namelookup.h>

namespace f77i {

namespace {

const umap<s::string, TT> kKeywords = {
  {"integer",     TT::INTEGER},
  {"real",        TT::REAL},
  {"double",      TT::DOUBLE},
  {"doubleprecision", TT::DBLPREC},
  {"precision",   TT::PRECISION},
  {"complex",     TT::COMPLEX},
  {"logical",     TT::LOGICAL},
  {"character",   TT::CHARACTER},
  {"if",          TT::IF},
  {"then",        TT::THEN},
  {"else",        TT::ELSE},
  {"elseif",      TT::ELSEIF},
  {"endif",       TT::ENDIF},
  {"do",          TT::DO},
  {"enddo",       TT::ENDDO},
  {"continue",    TT::CONTINUE},
  {"goto",        TT::GOTO},
  {"stop",        TT::STOP},
  {"pause",       TT::PAUSE},
  {"end",         TT::END},
  {"program",     TT::PROGRAM},
  {"subroutine",  TT::SUBROUTINE},
  {"function",    TT::FUNCTION},
  {"blockdata",   TT::BLOCKDATA},
  {"data",        TT::DATA},
  {"read",        TT::READ},
  {"write",       TT::WRITE},
  {"print",       TT::PRINT},
  {"type",        TT::TYPE},
  {"open",        TT::OPEN},
  {"close",       TT::CLOSE},
  {"rewind",      TT::REWIND},
  {"backspace",   TT::BACKSPACE},
  {"endfile",     TT::ENDFILE},
  {"format",      TT::FORMAT},
  {"common",      TT::COMMON},
  {"equivalence", TT::EQUIVALENCE},
  {"external",    TT::EXTERNAL},
  {"intrinsic",   TT::INTRINSIC},
  {"save",        TT::SAVE},
  {"parameter",   TT::PARAMETER},
  {"implicit",    TT::IMPLICIT},
  {"dimension",   TT::DIMENSION},
  {"none",        TT::NONE},
  {"entry",       TT::ENTRY},
  {"include",     TT::INCLUDE},
  {"call",        TT::CALL},
  {"return",      TT::RETURN},
  {"interface",   TT::INTERFACE},
  {"assign",      TT::ASSIGN},
  {"to",          TT::TO},
  {"inquire",     TT::INQUIRE},
  {"while",       TT::WHILE},
};

const umap<s::string, TT> kDotOps = {
  {"eq",   TT::EQ},
  {"ne",   TT::NE},
  {"lt",   TT::LT},
  {"le",   TT::LE},
  {"gt",   TT::GT},
  {"ge",   TT::GE},
  {"and",  TT::AND},
  {"or",   TT::OR},
  {"not",  TT::NOT},
  {"eqv",  TT::EQV},
  {"neqv", TT::NEQV},
  {"true", TT::TRUE},
  {"false",TT::FALSE},
};

s::size_t codepointSize(unsigned char c, Codepoint cp) {
  if (cp != Codepoint::UTF8) return 1;
  if ((c & 0x80) == 0x00) return 1;
  if ((c & 0xE0) == 0xC0) return 2;
  if ((c & 0xF0) == 0xE0) return 3;
  if ((c & 0xF8) == 0xF0) return 4;
  return 1;
}

// Counts codepoints in a string_view according to the given encoding.
// Returns the byte position of codepoint index `col`, or sv.size() if out of range.
s::size_t byteOffsetOfCol(s::string_view sv, int col, Codepoint cp) {
  int c = 0;
  s::size_t b = 0;
  while (b < sv.size() and c < col) {
    b += codepointSize(static_cast<unsigned char>(sv[b]), cp);
    c++;
  }
  return b;
}

// Returns the number of codepoints in sv.
int codepointCount(s::string_view sv, Codepoint cp) {
  int c = 0;
  s::size_t b = 0;
  while (b < sv.size()) {
    b += codepointSize(static_cast<unsigned char>(sv[b]), cp);
    c++;
  }
  return c;
}

bool isUnknownStart(char c) {
  if (c == ' ' or c == '\t' or c == '\f' or c == '!' or
      c == '\'' or c == '"' or c == '(' or c == ')' or
      c == '[' or c == ']' or
      c == ',' or c == ':' or c == ';' or c == '=' or
      c == '+' or c == '-' or c == '*' or c == '/')
    return false;
  if (static_cast<unsigned char>(c) >= 0x80) return true; // non-ASCII: unknown
  if (s::isdigit(static_cast<unsigned char>(c))) return false;
  if (s::isalpha(static_cast<unsigned char>(c))) return false;
  if (c == '_') return false;
  return true;
}

bool is_digit(char c) {
  return s::isdigit(static_cast<unsigned char>(c));
}

bool is_exponent_letter(char c) {
  char lc = static_cast<char>(s::tolower(static_cast<unsigned char>(c)));
  return lc == 'e' or lc == 'd';
}

// code[j] is an exponent letter (E/D): returns the byte end of the exponent
// (optional sign and at least one digit), or npos when it is malformed.
s::size_t exponent_end(s::string_view code, s::size_t j) {
  s::size_t k = j + 1;
  if (k < code.size() and (code[k] == '+' or code[k] == '-')) k++;
  if (k >= code.size() or not is_digit(code[k])) return s::string_view::npos;
  while (k < code.size() and is_digit(code[k])) k++;
  return k;
}

// Case-insensitive comparison of a token value with a lowercase word.
bool is_word(s::string_view value, s::string_view word) {
  return value.size() == word.size() and
         s::equal(value.begin(), value.end(), word.begin(),
                  [](char a, char b) {
                    return s::tolower(static_cast<unsigned char>(a)) == b;
                  });
}

// A '(' opens a complex constant only where an expression operand may
// start; after an identifier, keyword, label or at statement start it is a
// plain LPAREN (function call, array element, I/O control list, ...). A ':'
// ends the type of an array constructor, [COMPLEX :: (1.0, 2.0)].
bool complex_literal_allowed(const s::vector<Token>& tokens) {
  if (tokens.empty()) return false;
  switch (tokens.back().type) {
    case TT::EQUALS: case TT::LPAREN: case TT::COMMA: case TT::RPAREN:
    case TT::SLASH:  case TT::PLUS:   case TT::MINUS: case TT::STAR:
    case TT::DSTAR:  case TT::DSLASH: case TT::LBRACKET: case TT::COLON:
    case TT::EQ: case TT::NE: case TT::LT: case TT::LE: case TT::GT:
    case TT::GE:
    case TT::AND: case TT::OR: case TT::NOT: case TT::EQV: case TT::NEQV:
      return true;
    default:
      return false;
  }
}

// Keywords that start a statement, glued to the name or number after them
// once blanks are removed (ADR-043): INTEGERX, GOTO10, CALLSUB.
constexpr s::pair<s::string_view, TT> STATEMENT_KEYWORDS[] = {
  {"assign",      TT::ASSIGN},
  {"backspace",   TT::BACKSPACE},
  {"blockdata",   TT::BLOCKDATA},
  {"call",        TT::CALL},
  {"character",   TT::CHARACTER},
  {"close",       TT::CLOSE},
  {"common",      TT::COMMON},
  {"complex",     TT::COMPLEX},
  {"continue",    TT::CONTINUE},
  {"data",        TT::DATA},
  {"dimension",   TT::DIMENSION},
  {"do",          TT::DO},
  {"double",      TT::DOUBLE},
  {"doubleprecision", TT::DBLPREC},
  {"else",        TT::ELSE},
  {"elseif",      TT::ELSEIF},
  {"end",         TT::END},
  {"enddo",       TT::ENDDO},
  {"endfile",     TT::ENDFILE},
  {"endif",       TT::ENDIF},
  {"entry",       TT::ENTRY},
  {"equivalence", TT::EQUIVALENCE},
  {"external",    TT::EXTERNAL},
  {"format",      TT::FORMAT},
  {"function",    TT::FUNCTION},
  {"goto",        TT::GOTO},
  {"if",          TT::IF},
  {"implicit",    TT::IMPLICIT},
  {"include",     TT::INCLUDE},
  {"inquire",     TT::INQUIRE},
  {"integer",     TT::INTEGER},
  {"interface",   TT::INTERFACE},
  {"intrinsic",   TT::INTRINSIC},
  {"logical",     TT::LOGICAL},
  {"open",        TT::OPEN},
  {"parameter",   TT::PARAMETER},
  {"pause",       TT::PAUSE},
  {"print",       TT::PRINT},
  {"program",     TT::PROGRAM},
  {"read",        TT::READ},
  {"real",        TT::REAL},
  {"return",      TT::RETURN},
  {"rewind",      TT::REWIND},
  {"save",        TT::SAVE},
  {"stop",        TT::STOP},
  {"subroutine",  TT::SUBROUTINE},
  {"type",        TT::TYPE},
  {"write",       TT::WRITE},
};

// Unit keywords END may be glued to (END INTERFACE, Fortran 90 END
// SUBROUTINE, ...).
constexpr s::pair<s::string_view, TT> END_KEYWORDS[] = {
  {"interface",   TT::INTERFACE},
  {"program",     TT::PROGRAM},
  {"subroutine",  TT::SUBROUTINE},
  {"function",    TT::FUNCTION},
  {"blockdata",   TT::BLOCKDATA},
};

// Case-insensitive: value starts with the lowercase word.
bool starts_with_word(s::string_view value, s::string_view word) {
  return value.size() >= word.size() and
         is_word(value.substr(0, word.size()), word);
}

// The longest of keywords that value starts with and is longer than;
// UNKNOWN when there is none.
template <s::size_t N>
s::pair<s::string_view, TT> keyword_prefix(
    s::string_view value, const s::pair<s::string_view, TT> (&keywords)[N])
{
  s::pair<s::string_view, TT> best{s::string_view(), TT::UNKNOWN};
  for (const auto& kw : keywords)
    if (kw.first.size() < value.size() and
        kw.first.size() > best.first.size() and
        starts_with_word(value, kw.first))
      best = kw;
  return best;
}

// An identifier or a keyword token: a name once blanks are removed.
bool is_word_token(TT type) {
  return type == TT::IDENTIFIER or
         (static_cast<int>(type) >= static_cast<int>(TT::INTEGER) and
          static_cast<int>(type) <= static_cast<int>(TT::PRECISION));
}

bool is_type_keyword(TT type) {
  switch (type) {
    case TT::INTEGER: case TT::REAL: case TT::DOUBLE: case TT::DBLPREC:
    case TT::COMPLEX: case TT::LOGICAL: case TT::CHARACTER:
      return true;
    default:
      return false;
  }
}

// Index of the RPAREN matching the LPAREN at i, or tokens.size().
s::size_t matching_paren(const s::vector<Token>& tokens, s::size_t i) {
  int depth = 0;
  for (; i < tokens.size(); i++) {
    if (tokens[i].type == TT::LPAREN) depth++;
    if (tokens[i].type == TT::RPAREN and --depth == 0) return i;
  }
  return tokens.size();
}

// A name, up to two parenthesized groups and '=': an assignment or a
// statement function (IF(I) = 1, REALX = 1, DO10I = 1.10).
bool is_assignment(const s::vector<Token>& tokens, s::size_t i) {
  if (not is_word_token(tokens[i].type)) return false;
  s::size_t j = i + 1;
  for (int group = 0; group < 2 and j < tokens.size() and
                      tokens[j].type == TT::LPAREN; group++)
    j = matching_paren(tokens, j) + 1;
  return j < tokens.size() and tokens[j].type == TT::EQUALS;
}

// A name starting with DO, then a top-level '=' and a top-level ',' after
// it: DO10I=1,10 (F77 11.10.1).
bool is_do_loop(const s::vector<Token>& tokens, s::size_t i) {
  if (not is_word_token(tokens[i].type) or
      not starts_with_word(tokens[i].value, "do"))
    return false;
  int depth = 0;
  bool equals = false;
  for (s::size_t j = i + 1; j < tokens.size(); j++) {
    TT type = tokens[j].type;
    if (type == TT::LPAREN or type == TT::LBRACKET) depth++;
    if (type == TT::RPAREN or type == TT::RBRACKET) depth--;
    if (depth != 0) continue;
    if (type == TT::EQUALS) {
      if (equals) return false;
      equals = true;
    }
    if (type == TT::COMMA and equals) return true;
  }
  return false;
}

// Gives each constant of st.lits added since the last call its blank in
// st.text.
void place(Squeezed& st) {
  for (; st.placed < st.lits.size(); st.placed++) {
    st.text += ' ';
    st.lnos.push_back(st.lits[st.placed].lno);
  }
}

// Byte end of a character constant whose text starts at j, just after an
// opening quote delim: one past the closing quote, or npos when it is not
// closed within code.
s::size_t quote_end(s::string_view code, s::size_t j, char delim) {
  while (j < code.size()) {
    if (code[j] != delim) {
      j++;
    } else if (j + 1 < code.size() and code[j + 1] == delim) {
      j += 2; // doubled quote = escaped quote
    } else {
      return j + 1;
    }
  }
  return s::string_view::npos;
}

// Byte end of the character constant whose opening quote is at i, or npos
// when it is not terminated within code.
s::size_t char_constant_end(s::string_view code, s::size_t i) {
  return quote_end(code, i + 1, code[i]);
}

// No statement holds this many characters; larger counts saturate here
// and are reported when the statement ends.
constexpr s::size_t MAX_HOLLERITH = 1u << 24;

// The n of an nH constant whose digits are code[i, h).
s::size_t hollerith_count(s::string_view code, s::size_t i, s::size_t h) {
  s::size_t count = 0;
  for (s::size_t k = i; k < h; k++)
    count = s::min(count * 10 + static_cast<s::size_t>(code[k] - '0'),
                   MAX_HOLLERITH);
  return count;
}

// Byte end of the count characters after the H at h, or npos when fewer
// than count are left in code.
s::size_t hollerith_end(
    s::string_view code, s::size_t h, s::size_t count, Codepoint cp)
{
  s::size_t j = h + 1;
  for (s::size_t c = 0; c < count; c++) {
    if (j >= code.size()) return s::string_view::npos;
    j += codepointSize(static_cast<unsigned char>(code[j]), cp);
  }
  return s::min(j, code.size());
}

struct HollerithTake {
  s::size_t bytes;  // taken from the line
  s::size_t blanks; // taken from the padding after it
  s::size_t left;   // characters still to take after both
};

// Takes up to left characters of a Hollerith constant from chars, the rest
// of a line, then from the pad blanks that fill the line to SCMaxCol.
HollerithTake take_hollerith(
    s::size_t left, s::string_view chars, s::size_t pad, Codepoint cp)
{
  s::size_t avail = static_cast<s::size_t>(codepointCount(chars, cp));
  if (left <= avail)
    return {byteOffsetOfCol(chars, static_cast<int>(left), cp), 0, 0};
  left -= avail;
  s::size_t blanks = s::min(left, pad);
  return {chars.size(), blanks, left - blanks};
}

char lower(char c) {
  return static_cast<char>(s::tolower(static_cast<unsigned char>(c)));
}

bool is_name_char(char c) {
  return s::isalnum(static_cast<unsigned char>(c)) or c == '_' or c == '$';
}

// text[j] follows a constant: returns the byte end of its kind suffix _8 or
// _NAME (Fortran 90, which gfortran -std=legacy accepts), or j without one.
s::size_t kind_suffix_end(s::string_view text, s::size_t j) {
  if (j + 1 >= text.size() or text[j] != '_') return j;
  s::size_t k = j + 1;
  if (is_digit(text[k])) {
    while (k < text.size() and is_digit(text[k])) k++;
    return k;
  }
  if (not s::isalpha(static_cast<unsigned char>(text[k]))) return j;
  while (k < text.size() and is_name_char(text[k])) k++;
  return k;
}

// B, O, Z, or X (rejected), the letter of a BOZ constant
bool is_boz_letter(char c) {
  char lc = lower(c);
  return lc == 'b' or lc == 'o' or lc == 'z' or lc == 'x';
}

// The squeezed text ends with a lone BOZ letter, not the end of a name: a
// quote after it starts a BOZ constant (Z + $'1F' on the next line).
bool ends_with_boz_letter(s::string_view text) {
  return not text.empty() and is_boz_letter(text.back()) and
         (text.size() == 1 or not is_name_char(text[text.size() - 2]));
}

// The lines of source, a CR before each LF dropped (CRLF files, ADR-040).
s::vector<s::string_view> split_lines(s::string_view source) {
  s::vector<s::string_view> lines;
  s::size_t pos = 0;
  while (pos <= source.size()) {
    s::size_t nl = s::min(source.find('\n', pos), source.size());
    s::string_view line = source.substr(pos, nl - pos);
    if (not line.empty() and line.back() == '\r') line.remove_suffix(1);
    lines.push_back(line);
    if (nl == source.size()) break;
    pos = nl + 1;
  }
  return lines;
}

// Start of the digits ending text that count the characters of a
// Hollerith constant whose H comes next, or npos: digits that end a name
// (DO10H, X2H), the fraction of a real constant (1.2H) or the length in a
// type statement (REAL*8 H, CHARACTER*8 HX) are no count.
s::size_t hollerith_digits(s::string_view text) {
  s::size_t k = text.size();
  while (k > 0 and is_digit(text[k - 1])) k--;
  if (k == text.size()) return s::string_view::npos;
  if (k == 0) return k;
  char prev = text[k - 1];
  // after a dotted operator (.EQ.2H) it is a count
  bool dot_op = k >= 2 and s::isalpha(static_cast<unsigned char>(text[k - 2]));
  if (is_name_char(prev) or (prev == '.' and not dot_op))
    return s::string_view::npos;
  // only the length right after the statement's type keyword is exempt
  // (the tokens are not known yet, so the keyword is matched as text);
  // an entity length (CHARACTER C*4 HXY, invalid anyway) is not
  if (prev == '*')
    for (s::string_view word :
         {"integer", "real", "complex", "logical", "character"})
      if (is_word(text.substr(0, k - 1), word)) return s::string_view::npos;
  return k;
}

// The start of a STOP or PAUSE statement with a Hollerith code, as
// squeezed text: STOP2HA.  h is the index of the H.
struct StopHollerith {
  s::string_view stmt;  // "STOP" or "PAUSE"
  s::size_t h;
  s::size_t count;
};

s::optional<StopHollerith> stop_hollerith(s::string_view text) {
  s::string_view stmt = starts_with_word(text, "stop") ? "STOP"
                      : starts_with_word(text, "pause") ? "PAUSE"
                      : "";
  if (stmt.empty()) return s::nullopt;
  s::size_t h = stmt.size();
  while (h < text.size() and is_digit(text[h])) h++;
  if (h == stmt.size() or h == text.size() or lower(text[h]) != 'h')
    return s::nullopt;
  return StopHollerith{stmt, h, hollerith_count(text, stmt.size(), h)};
}

// gfortran: "STOP code at (1) must be either INTEGER or CHARACTER type"
// for a quote among the Hollerith characters, "Syntax error in STOP
// statement" for one after them.
s::string stop_code_error(const StopHollerith& sh, bool inside) {
  return inside ? s::string(sh.stmt) + " code must be INTEGER or CHARACTER"
                : "syntax error in " + s::string(sh.stmt) + " statement";
}

} // anonymous namespace

s::size_t Lexer::tryParseSignedNumber(s::string_view code, s::size_t i) const {
  s::size_t j = i;
  s::size_t n = code.size();

  if (j < n and (code[j] == '+' or code[j] == '-'))
    j++;

  if (j >= n)
    return i;

  bool has_digits = false;

  if (code[j] == '.'
      and j + 1 < n
      and s::isdigit(static_cast<unsigned char>(code[j + 1]))) {
    // starts with decimal point
    j++;
    while (j < n and s::isdigit(static_cast<unsigned char>(code[j]))) {
      j++;
      has_digits = true;
    }
  } else if (s::isdigit(static_cast<unsigned char>(code[j]))) {
    while (j < n and s::isdigit(static_cast<unsigned char>(code[j]))) {
      j++;
      has_digits = true;
    }
    // optional decimal point
    if (j < n and code[j] == '.') {
      char next = (j + 1 < n) ? code[j + 1] : '\0';
      // 1.D0, but not the operator of 1.EQ.2
      bool exponent = is_exponent_letter(next) and
                      exponent_end(code, j + 1) != s::string_view::npos;
      if (exponent or not s::isalpha(static_cast<unsigned char>(next))) {
        j++; // consume '.'
        while (j < n and s::isdigit(static_cast<unsigned char>(code[j])))
          j++;
      }
    }
  } else {
    return i; // no number
  }

  if (not has_digits)
    return i;

  // optional exponent
  if (j < n and is_exponent_letter(code[j])) {
    s::size_t k = exponent_end(code, j);
    if (k != s::string_view::npos) j = k;
  }

  return kind_suffix_end(code, j);
}

// At the '(' of squeezed text, which has no blanks.
s::size_t Lexer::tryParseComplexLiteral(s::string_view code, s::size_t i) const {
  s::size_t n = code.size();
  s::size_t end1 = tryParseSignedNumber(code, i + 1);
  if (end1 == i + 1 or end1 >= n or code[end1] != ',') return i;
  s::size_t end2 = tryParseSignedNumber(code, end1 + 1);
  if (end2 == end1 + 1 or end2 >= n or code[end2] != ')') return i;
  return end2 + 1;
}

TT Lexer::parseDotToken(
    s::size_t& out_end, s::string_view code, s::size_t i) const
{
  s::size_t n = code.size();
  s::size_t j = i + 1; // skip leading '.'

  s::size_t name_start = j;
  while (j < n and s::isalpha(static_cast<unsigned char>(code[j])))
    j++;

  if (j >= n or code[j] != '.') {
    out_end = i + 1;
    return TT::UNKNOWN;
  }

  auto dot_result = namelookup(code.substr(name_start, j - name_start), kDotOps);
  if (dot_result) {
    out_end = j + 1; // include closing '.'
    return *dot_result;
  }

  out_end = i + 1;
  return TT::UNKNOWN;
}

// Blanks that pad the code field code to SCMaxCol: a character or
// Hollerith constant continued on the next line, or a Hollerith constant
// longer than the rest of its line, takes them (gfortran; a tab-format
// line counts from column 7 as well).
s::size_t Lexer::padding(s::string_view code) const {
  int width = mConf.SCMaxCol + 1 - mConf.SCSrcCol;
  return static_cast<s::size_t>(
      s::max(0, width - codepointCount(code, mConf.codepoint)));
}

// Goes on with the constant open still on this continuation line's code
// field; returns the bytes of code it took.  open stays open when it does
// not end on this line.
s::size_t Lexer::resume_literal(
    s::vector<Token>& tokens,
    s::string_view code,
    OpenLiteral& open)
{
  if (open.type == TT::BOZ_LITERAL) {
    // the digits go on; the line end and pad blanks are ignored among them
    s::size_t close = code.find(open.delim);
    if (close == s::string_view::npos) {
      open.text.append(code);
      return code.size();
    }
    open.text.append(code.substr(0, close + 1));
    check_boz(open.text, open.lno);
    emit(tokens, open);
    return close + 1;
  }
  if (open.type == TT::HOLLERITH) {
    HollerithTake take =
        take_hollerith(open.left, code, padding(code), mConf.codepoint);
    open.left = take.left;
    open.text.append(code.substr(0, take.bytes));
    open.text.append(take.blanks, ' ');
    if (open.left == 0) emit(tokens, open);
    return take.bytes;
  }
  // the whole text is scanned again: a quote closing a full line followed
  // by a quote on this one is a doubled quote
  s::size_t base = open.text.size();
  open.text.append(code);
  s::size_t end = char_constant_end(open.text, 0);
  if (end == s::string_view::npos) {
    open.text.append(padding(code), ' ');
    return code.size();
  }
  s::size_t used = end > base ? end - base : 0;
  // closed by the last column of a full line: may go on again
  if (used == code.size() and used > 0 and padding(code) == 0)
    return used;
  open.text.resize(end);
  emit(tokens, open);
  return used;
}

// The statement ends with open still open: a constant closed by the last
// column of its line is complete, anything else is an error.
void Lexer::close_literal(s::vector<Token>& tokens, OpenLiteral& open) {
  s::string first = open.text.substr(0, open.shown);
  if (open.type == TT::HOLLERITH)
    throw syntax_error(line_msg(open.lno,
        "invalid Hollerith constant '" + first + "'"));
  if (open.type == TT::BOZ_LITERAL)
    throw syntax_error(line_msg(open.lno,
        "unterminated BOZ constant " + first));
  if (open.format or
      char_constant_end(open.text, 0) == s::string_view::npos)
    throw syntax_error(line_msg(open.lno, "unterminated character constant"));
  emit(tokens, open);
}

// Checks the whole BOZ constant text, its letter first and its closing
// quote last.  Blanks among the digits are ignored, as gfortran does in
// fixed form, also the line ends of one continued on the next line.
void Lexer::check_boz(s::string_view text, int lno) const {
  char letter = lower(text.front());
  s::string shown(text);
  // gfortran -std=legacy: "uses nonstandard X instead of Z"
  if (letter == 'x')
    throw syntax_error(line_msg(lno, "hexadecimal constant " + shown +
        " uses the nonstandard X instead of Z"));
  int radix = letter == 'b' ? 2 : letter == 'o' ? 8 : 16;
  s::size_t q = text.find_first_of("'\"");
  bool digits = false;
  for (char c : text.substr(q + 1, text.size() - q - 2)) {
    if (c == ' ' or c == '\t') continue;
    int d = s::isdigit(static_cast<unsigned char>(c)) ? c - '0'
          : lower(c) >= 'a' and lower(c) <= 'f' ? lower(c) - 'a' + 10
          : radix;
    if (d >= radix)
      throw syntax_error(line_msg(lno, "invalid digit '" + s::string(1, c) +
          "' in BOZ constant " + shown));
    digits = true;
  }
  if (not digits)
    throw syntax_error(line_msg(lno, "BOZ constant " + shown +
        " has no digits"));
}

// The BOZ letter code[i] after the character constant that st ends with,
// also past blanks or a line end ('1F' X, '1F' + $X), is the postfix BOZ
// form '1F'X, which gfortran -std=legacy rejects; a name char after the
// letter makes it a name. INCLUDE 'k.inc' X is no expression (gfortran:
// Unclassifiable statement).
void Lexer::check_postfix_boz(
    const Squeezed& st,
    s::string_view code,
    s::size_t i,
    int lno) const
{
  if (not is_boz_letter(code[i]) or st.text.empty() or
      st.text.back() != ' ' or st.lits.empty() or
      st.lits.back().type != TT::CHR_LITERAL or
      is_word(s::string_view(st.text).substr(0, st.text.size() - 1),
              "include"))
    return;
  s::size_t k = code.find_first_not_of(" \t", i + 1);
  if (k != s::string_view::npos and is_name_char(code[k])) return;
  throw syntax_error(line_msg(lno, "BOZ constant " +
      s::string(st.lits.back().value) + code[i] +
      " uses the nonstandard postfix form"));
}

// The first quote of a statement, at code[i]: in one that starts like a
// Hollerith STOP or PAUSE code (STOP 2HA', STOP 2HA 'X') st records its
// line and whether it is among the Hollerith characters, counted as
// written, blanks included, and nothing follows them; one whose H ends an
// earlier line took that line's pad blanks, so the quote comes after it.
void Lexer::note_stop_quote(
    Squeezed& st,
    s::string_view code,
    s::size_t i,
    int lno) const
{
  if (st.quote_seen) return;
  st.quote_seen = true;
  s::optional<StopHollerith> sh = stop_hollerith(st.text);
  if (not sh) return;
  st.stop_quote_lno = lno;
  if (st.lnos[sh->h] != lno) return;
  // the H in code: as many non-blanks before it as st.text has from this
  // line (letters and digits only)
  s::size_t before = static_cast<s::size_t>(
      s::count(st.lnos.begin(), st.lnos.begin() + sh->h, lno));
  s::size_t h = code.find_first_not_of(" \t");
  for (; before > 0; before--)
    h = code.find_first_not_of(" \t", h + 1);
  s::size_t chars = static_cast<s::size_t>(codepointCount(
      code.substr(h + 1, i - h - 1), mConf.codepoint));
  // more after the Hollerith characters (STOP 2HA'B') is a syntax error
  s::size_t end = hollerith_end(code, h, sh->count, mConf.codepoint);
  st.stop_quote_inside = chars < sh->count and
      (end == s::string_view::npos or
       code.find_first_not_of(" \t", end) == s::string_view::npos);
}

// At the end of a statement that starts like a Hollerith STOP or PAUSE code
// and has a quote: without a top-level '=' it is no assignment
// (STOP2HA(ICHAR('A')) = 'X' is one), so never valid; both reject it, the
// message is gfortran's.  An assignment ending in an unterminated
// character constant (STOP 3HA=') gets it too, counted on the squeezed
// text.
void Lexer::check_stop_code(
    const Squeezed& st,
    const OpenLiteral& open) const
{
  if (st.stop_quote_lno < 0) return;
  s::optional<StopHollerith> sh = stop_hollerith(st.text);
  int depth = 0;
  bool assignment = false;
  for (char c : st.text) {
    if (c == '(') depth++;
    else if (c == ')') depth--;
    else if (c == '=' and depth == 0) assignment = true;
  }
  if (not assignment)
    throw syntax_error(line_msg(st.stop_quote_lno,
        stop_code_error(*sh, st.stop_quote_inside)));
  if (open.type != TT::CHR_LITERAL or
      char_constant_end(open.text, 0) != s::string_view::npos)
    return;
  bool inside = st.text.size() - sh->h - 1 < sh->count;
  throw syntax_error(line_msg(open.lno, stop_code_error(*sh, inside)));
}

// Reads one code-field fragment into st, its blanks dropped outside
// character, Hollerith and BOZ constants, which go to st.lits as written.
// Returns the byte offset of the '(' that opens a FORMAT statement's
// specification (left to tokenize_format_spec), or code.size() when the
// whole fragment was read.  A character or Hollerith constant open at the
// end of code is left in open.
s::size_t Lexer::squeeze(
    Squeezed& st,
    s::string_view code,
    int lno,
    OpenLiteral& open)
{
  s::size_t n = code.size();
  s::size_t i = 0;
  int llno = st.llno;

  if (open.type != TT::UNKNOWN) {
    i = resume_literal(st.lits, code, open);
    place(st);
    if (open.type != TT::UNKNOWN) return n;
  }

  while (i < n) {
    char c = code[i];

    // a form feed is a blank in the code field (gfortran)
    if (c == ' ' or c == '\t' or c == '\f') {
      i++;
      continue;
    }

    // inline comment
    if (c == '!') break;

    // FORMAT, its letters possibly spread over blanks and lines
    if (c == '(' and is_word(st.text, "format")) return i;

    // the quote of a BOZ constant Z'1F', O'17', B'101' (extension,
    // ADR-041): its letter, not the end of a name, is the last of st.text,
    // also from the line before (Z + $'1F'); its digits may go on on the
    // next line (Z'1 + $F')
    if ((c == '\'' or c == '"') and ends_with_boz_letter(st.text)) {
      i = start_boz(st, code, i, open);
      if (open.type != TT::UNKNOWN) return n;
      continue;
    }

    // string literals; one open at the end of the line, or closed by its
    // last column, may go on on a continuation line
    if (c == '\'' or c == '"') {
      note_stop_quote(st, code, i, lno);
      s::size_t j = char_constant_end(code, i);
      if (j == s::string_view::npos or (j == n and padding(code) == 0)) {
        open = OpenLiteral{s::string(code.substr(i)), n - i, 0,
                           TT::CHR_LITERAL, lno, llno, code[i], false};
        if (j == s::string_view::npos)
          open.text.append(padding(code), ' ');
        return n;
      }
      st.lits.push_back(Token{
          TT::CHR_LITERAL, lno, llno, code.substr(i, j - i)});
      place(st);
      i = j;
      continue;
    }

    // Hollerith constant: nH, blanks allowed in and after the count n
    if (c == 'H' or c == 'h') {
      s::size_t digits = hollerith_digits(st.text);
      if (digits != s::string_view::npos) {
        i = start_hollerith(st, code, i, digits, open);
        if (open.type != TT::UNKNOWN) return n;
        continue;
      }
    }

    check_postfix_boz(st, code, i, lno);
    s::size_t size = s::min(codepointSize(static_cast<unsigned char>(c),
                                          mConf.codepoint), n - i);
    st.text.append(code.substr(i, size));
    st.lnos.insert(st.lnos.end(), size, lno);
    i += size;
  }
  return n;
}

// The BOZ constant whose letter ends st.text and whose opening quote is
// code[q]: the letter is taken back from st.text; one not closed on this
// line is left in open.  Returns the byte offset after what it took.
s::size_t Lexer::start_boz(
    Squeezed& st,
    s::string_view code,
    s::size_t q,
    OpenLiteral& open)
{
  int lno = st.lnos.back();
  s::string text = st.text.substr(st.text.size() - 1);
  st.text.pop_back();
  st.lnos.pop_back();
  s::size_t close = code.find(code[q], q + 1);
  if (close == s::string_view::npos) {
    text += code.substr(q);
    s::size_t shown = text.size();
    open = OpenLiteral{s::move(text), shown, 0, TT::BOZ_LITERAL, lno,
                       st.llno, code[q], false};
    return code.size();
  }
  text += code.substr(q, close + 1 - q);
  check_boz(text, lno);
  st.lits.push_back(Token{TT::BOZ_LITERAL, lno, st.llno, keep(s::move(text))});
  place(st);
  return close + 1;
}

// The Hollerith constant whose count is st.text from digits on and whose H
// is code[h]: its n characters are taken verbatim, past the end of the
// line from its padding and continuation lines.  Returns the byte offset
// after what it took of code.
s::size_t Lexer::start_hollerith(
    Squeezed& st,
    s::string_view code,
    s::size_t h,
    s::size_t digits,
    OpenLiteral& open)
{
  Codepoint cp = mConf.codepoint;
  s::string count_text = st.text.substr(digits);
  int lno = st.lnos[digits];
  st.text.resize(digits);
  st.lnos.resize(digits);
  s::size_t count = hollerith_count(count_text, 0, count_text.size());
  if (count == 0)
    throw syntax_error(line_msg(lno, "invalid Hollerith constant '" +
        count_text + s::string(code.substr(h)) + "'"));
  s::size_t end = hollerith_end(code, h, count, cp);
  if (end != s::string_view::npos) {
    // written nH on one line: a view of the source
    s::size_t from = h - s::min(h, count_text.size());
    s::string_view value = code.substr(from, h - from) == count_text
        ? code.substr(from, end - from)
        : keep(count_text + s::string(code.substr(h, end - h)));
    st.lits.push_back(Token{TT::HOLLERITH, lno, st.llno, value});
    place(st);
    return end;
  }
  s::string text = count_text + s::string(code.substr(h));
  s::size_t shown = text.size();
  open = OpenLiteral{s::move(text), shown, count, TT::HOLLERITH, lno,
                     st.llno, '\'', false};
  HollerithTake take =
      take_hollerith(open.left, code.substr(h + 1), padding(code), cp);
  open.left = take.left;
  open.text.append(take.blanks, ' ');
  if (open.left == 0) {
    emit(st.lits, open);
    place(st);
  }
  return code.size();
}

// Tokenizes the squeezed statement text from byte from on, a blank being
// the next of st.lits.  With int_only a number at from is its digits only
// (REAL*8E1 declares E1, DO10D1=1,2 runs D1).
void Lexer::scan(
    s::vector<Token>& tokens,
    const Squeezed& st,
    s::string_view text,
    s::size_t from,
    bool int_only) const
{
  s::size_t n = text.size();
  s::size_t i = from;
  s::size_t lit = static_cast<s::size_t>(
      s::count(text.begin(), text.begin() + from, ' '));
  Codepoint cp = mConf.codepoint;
  int llno = st.llno;
  // the text of a malformed constant, up to the next constant
  auto rest = [&](s::size_t at) {
    return s::string(text.substr(at, text.find(' ', at) - at));
  };

  while (i < n) {
    unsigned char c = static_cast<unsigned char>(text[i]);
    int lno = st.lnos[i];

    if (c == ' ') {
      tokens.push_back(st.lits[lit++]);
      i++;
      continue;
    }

    // opening paren: complex literal where an operand may start
    if (c == '(') {
      s::size_t end = complex_literal_allowed(tokens)
          ? tryParseComplexLiteral(text, i) : i;
      if (end > i) {
        tokens.push_back(Token{
            TT::CMPX_LITERAL, lno, llno, text.substr(i, end - i)});
        i = end;
      } else {
        tokens.push_back(Token{TT::LPAREN, lno, llno, text.substr(i, 1)});
        i++;
      }
      continue;
    }

    TT single = c == ')' ? TT::RPAREN : c == ',' ? TT::COMMA
              : c == ':' ? TT::COLON : c == ';' ? TT::SEMICOLON
              : c == '=' ? TT::EQUALS : c == '+' ? TT::PLUS
              : c == '-' ? TT::MINUS : c == '[' ? TT::LBRACKET
              : c == ']' ? TT::RBRACKET : TT::UNKNOWN;
    if (single != TT::UNKNOWN) {
      tokens.push_back(Token{single, lno, llno, text.substr(i, 1)});
      i++;
      continue;
    }

    if (c == '*' or c == '/') {
      bool twice = i + 1 < n and text[i + 1] == text[i];
      TT tt = c == '*' ? (twice ? TT::DSTAR : TT::STAR)
                       : (twice ? TT::DSLASH : TT::SLASH);
      tokens.push_back(Token{tt, lno, llno, text.substr(i, twice ? 2 : 1)});
      i += twice ? 2 : 1;
      continue;
    }

    // dot: dotted operator or real literal starting with '.'
    if (c == '.') {
      if (i + 1 < n and is_digit(text[i + 1])) {
        s::size_t j = i + 1;
        while (j < n and is_digit(text[j])) j++;
        TT tt = TT::RL_LITERAL;
        if (j < n and is_exponent_letter(text[j])) {
          s::size_t k = exponent_end(text, j);
          if (k == s::string_view::npos)
            throw syntax_error(line_msg(lno, "malformed exponent in '" +
                rest(i) + "'"));
          if (lower(text[j]) == 'd') tt = TT::DBL_LITERAL;
          j = k;
        }
        j = kind_suffix_end(text, j);
        tokens.push_back(Token{tt, lno, llno, text.substr(i, j - i)});
        i = j;
      } else {
        s::size_t out_end = i + 1;
        TT tt = parseDotToken(out_end, text, i);
        if (tt == TT::TRUE or tt == TT::FALSE)
          out_end = kind_suffix_end(text, out_end);
        tokens.push_back(Token{tt, lno, llno, text.substr(i, out_end - i)});
        i = out_end;
      }
      continue;
    }

    // number literal starting with digit
    if (s::isdigit(c)) {
      s::size_t j = i;
      while (j < n and is_digit(text[j])) j++;
      TT tt = TT::INT_LITERAL;

      if (int_only and i == from) {
        // the digits only
      } else {
        // check for decimal point
        if (j < n and text[j] == '.') {
          char after_dot = (j + 1 < n) ? text[j + 1] : '\0';
          bool is_exp_letter = is_exponent_letter(after_dot);
          // a dotted operator (1.EQ.2) wins over an exponent (1.E5)
          s::size_t op_end = j;
          bool is_dot_op = parseDotToken(op_end, text, j) != TT::UNKNOWN;
          if (not is_dot_op
              and (not s::isalpha(static_cast<unsigned char>(after_dot))
                   or is_exp_letter)) {
            j++;
            while (j < n and is_digit(text[j])) j++;
            tt = TT::RL_LITERAL;
          }
          // else: '.' starts a dotted operator, don't consume it
        }

        // check for exponent
        if (j < n and is_exponent_letter(text[j])) {
          s::size_t k = exponent_end(text, j);
          if (k != s::string_view::npos) {
            tt = lower(text[j]) == 'd' ? TT::DBL_LITERAL : TT::RL_LITERAL;
            j = k;
          } else if (tt == TT::RL_LITERAL) {
            throw syntax_error(line_msg(lno, "malformed exponent in '" +
                rest(i) + "'"));
          }
          // else: integer followed by E/D is not an exponent (8DESC),
          // leave the letter for the next token
        }
        // the kind prefix of a character constant, 1_'A', is a token 1_
        if (tt == TT::INT_LITERAL and j + 1 < n and text[j] == '_' and
            text[j + 1] == ' ')
          j++;
        else
          j = kind_suffix_end(text, j);
      }

      tokens.push_back(Token{tt, lno, llno, text.substr(i, j - i)});
      i = j;
      continue;
    }

    // identifier or keyword (ASCII only: alpha or '_')
    if (s::isalpha(c) or c == '_') {
      s::size_t j = i;
      while (j < n and is_name_char(text[j])) j++;
      s::string_view raw = text.substr(i, j - i);
      auto kw_result = namelookup(raw, kKeywords);
      tokens.push_back(Token{
          kw_result ? *kw_result : TT::IDENTIFIER, lno, llno, raw});
      i = j;
      continue;
    }

    // unknown: greedily consume consecutive unknown codepoints
    s::size_t j = i + codepointSize(c, cp);
    while (j < n and text[j] != ' ' and isUnknownStart(text[j]))
      j += codepointSize(static_cast<unsigned char>(text[j]), cp);
    tokens.push_back(Token{TT::UNKNOWN, lno, llno, text.substr(i, j - i)});
    i = j;
  }
}

// Tokenizes the statement read into st and empties st.
void Lexer::flush(s::vector<Token>& tokens, Squeezed& st) {
  if (not st.text.empty()) {
    s::string_view text = keep(s::move(st.text));
    s::size_t first = tokens.size();
    scan(tokens, st, text, 0, false);
    split_statement(tokens, first, st, text);
    // a typed FUNCTION header may follow END (also END FUNCTION ... of an
    // interface body) and INTERFACE, not END INTERFACE
    st.unit_start = tokens[first].type == TT::INTERFACE or
        (tokens[first].type == TT::END and
         (tokens.size() == first + 1 or
          tokens[first + 1].type != TT::INTERFACE));
  }
  st.text.clear();
  st.lits.clear();
  st.lnos.clear();
  st.placed = 0;
  st.stop_quote_lno = -1;
  st.quote_seen = false;
  st.stop_quote_inside = false;
}

// Token at becomes its first length bytes, of type type; what followed is
// tokenized again, with int_only a number right after it taking digits
// only.
void Lexer::split(
    s::vector<Token>& tokens,
    s::size_t at,
    s::size_t length,
    TT type,
    const Squeezed& st,
    s::string_view text,
    bool int_only) const
{
  Token& t = tokens[at];
  s::size_t from = static_cast<s::size_t>(t.value.data() - text.data()) +
                   length;
  t.type = type;
  t.value = t.value.substr(0, length);
  tokens.resize(at + 1);
  scan(tokens, st, text, from, int_only);
}

// Tokenizes the text from token at on again, a number there taking digits
// only.
void Lexer::rescan(
    s::vector<Token>& tokens,
    s::size_t at,
    const Squeezed& st,
    s::string_view text) const
{
  s::size_t from = static_cast<s::size_t>(tokens[at].value.data() -
                                          text.data());
  tokens.resize(at);
  scan(tokens, st, text, from, true);
}

// Without blanks a statement keyword is glued to the name or number after
// it (INTEGERX, GOTO10, DO10I=1,10, IF(X)CALLS): classifies the statement
// whose tokens start at first, as F77 compilers do, and splits the
// keywords off (ADR-043).  An assignment keeps its target whole (DO10I =
// 1.10 assigns DO10I).
void Lexer::split_statement(
    s::vector<Token>& tokens,
    s::size_t first,
    const Squeezed& st,
    s::string_view text) const
{
  // the statement of a logical IF is split in turn, in a loop: IF (A)
  // IF (B) ... may repeat many times
  for (s::size_t at = first; at < tokens.size();)
    at = split_keywords(tokens, at, st, text);
}

// Splits the keywords of the statement whose tokens start at first;
// returns where the statement of a logical IF starts, to be split next, or
// tokens.size().
s::size_t Lexer::split_keywords(
    s::vector<Token>& tokens,
    s::size_t first,
    const Squeezed& st,
    s::string_view text) const
{
  // DO label var: the label is digits only (DO10D1=1,2)
  if (is_do_loop(tokens, first)) {
    if (tokens[first].value.size() > 2)
      split(tokens, first, 2, TT::DO, st, text, true);
    return tokens.size();
  }
  if (is_assignment(tokens, first)) return tokens.size();
  TT type = tokens[first].type;
  if (type == TT::IDENTIFIER) {
    auto [word, kw] = keyword_prefix(tokens[first].value, STATEMENT_KEYWORDS);
    if (kw == TT::UNKNOWN) return tokens.size();
    split(tokens, first, word.size(), kw, st, text, kw == TT::DO);
    type = kw;
  }
  s::size_t next = first + 1;
  bool word_next = next < tokens.size() and
                   tokens[next].type == TT::IDENTIFIER;

  if (is_type_keyword(type)) {
    split_type(tokens, first, st, text);

  } else if (type == TT::IMPLICIT) {
    // IMPLICIT DOUBLE COMPLEX (Z), ..., at the start of each type
    for (s::size_t i = next; i < tokens.size(); i++) {
      if (i != next and tokens[i - 1].type != TT::COMMA) continue;
      if (tokens[i].type == TT::IDENTIFIER and
          starts_with_word(tokens[i].value, "double"))
        split(tokens, i, 6, TT::DOUBLE, st, text);
    }

  } else if (type == TT::IF) {
    // the statement of a logical IF
    if (next >= tokens.size() or tokens[next].type != TT::LPAREN)
      return tokens.size();
    s::size_t stmt = matching_paren(tokens, next) + 1;
    if (stmt < tokens.size() and tokens[stmt].type != TT::THEN) return stmt;

  } else if (type == TT::ASSIGN) {
    // ASSIGN 10 TO I
    s::size_t to = next + 1;
    if (to < tokens.size() and tokens[next].type == TT::INT_LITERAL and
        tokens[to].type == TT::IDENTIFIER and
        starts_with_word(tokens[to].value, "to"))
      split(tokens, to, 2, TT::TO, st, text);

  } else if (type == TT::DO) {
    // DO [label [,]] WHILE (e)
    s::size_t i = next;
    if (i < tokens.size() and tokens[i].type == TT::INT_LITERAL) i++;
    if (i < tokens.size() and tokens[i].type == TT::COMMA) i++;
    if (i < tokens.size() and tokens[i].type == TT::IDENTIFIER and
        starts_with_word(tokens[i].value, "while"))
      split(tokens, i, 5, TT::WHILE, st, text);

  } else if (type == TT::STOP or type == TT::PAUSE) {
    split_stop_code(tokens, next, st, text);

  } else if (type == TT::END and word_next) {
    auto [word, kw] = keyword_prefix(tokens[next].value, END_KEYWORDS);
    if (kw != TT::UNKNOWN) split(tokens, next, word.size(), kw, st, text);
  }
  return tokens.size();
}

// STOP 4HABCD: squeeze cannot take 4H as a Hollerith count, the statement
// may be an assignment (STOP4HAB = 1, gfortran), so the count is a number
// and the text a name; once the statement is known to be a STOP or PAUSE
// they become the Hollerith constant gfortran reads (and rejects as a STOP
// code).  Its text is cut where blanks were dropped from it.
void Lexer::split_stop_code(
    s::vector<Token>& tokens,
    s::size_t at,
    const Squeezed& st,
    s::string_view text) const
{
  if (at + 1 >= tokens.size() or tokens[at].type != TT::INT_LITERAL or
      not is_word_token(tokens[at + 1].type))
    return;
  Token count = tokens[at];
  s::string_view name = tokens[at + 1].value;
  if (count.value.data() + count.value.size() != name.data() or
      lower(name.front()) != 'h')
    return;
  s::size_t from = static_cast<s::size_t>(count.value.data() - text.data());
  s::size_t h = from + count.value.size();
  s::size_t n = hollerith_count(text, from, h);
  if (n == 0)
    throw syntax_error(line_msg(count.lno, "invalid Hollerith constant '" +
        s::string(text.substr(from, text.find(' ', from) - from)) + "'"));
  s::size_t end = s::min({h + 1 + n, text.find(' ', h), text.size()});
  tokens.resize(at);
  tokens.push_back(Token{TT::HOLLERITH, count.lno, count.llno,
                         text.substr(from, end - from)});
  scan(tokens, st, text, end, false);
}

// After the keyword of a type statement at first: DOUBLE COMPLEX, a length
// of digits only (REAL*8E1 declares E1) and, where a unit may start, a
// FUNCTION header (REALFUNCTIONF(X)); elsewhere REAL FUNCTIONF(10) declares
// the array FUNCTIONF, as in gfortran.
void Lexer::split_type(
    s::vector<Token>& tokens,
    s::size_t first,
    const Squeezed& st,
    s::string_view text) const
{
  s::size_t i = first + 1;
  auto at = [&](s::size_t k, TT type) {
    return k < tokens.size() and tokens[k].type == type;
  };
  if (tokens[first].type == TT::DOUBLE and at(i, TT::IDENTIFIER) and
      starts_with_word(tokens[i].value, "complex")) {
    split(tokens, i, 7, TT::COMPLEX, st, text);
    i++;
  } else if (tokens[first].type == TT::DOUBLE and at(i, TT::COMPLEX)) {
    i++;
  }
  if (at(i, TT::STAR)) {
    i++;
    if (at(i, TT::RL_LITERAL) or at(i, TT::DBL_LITERAL) or
        (at(i, TT::INT_LITERAL) and
         tokens[i].value.find('_') != s::string_view::npos))
      rescan(tokens, i, st, text);
    if (at(i, TT::LPAREN)) i = matching_paren(tokens, i);
    i++;
    if (at(i, TT::COMMA)) i++;
  }
  if (not st.unit_start or not at(i, TT::IDENTIFIER) or
      not at(i + 1, TT::LPAREN) or tokens[i].value.size() <= 8 or
      not starts_with_word(tokens[i].value, "function"))
    return;
  // a dummy argument list: names, '*' and commas, ending the statement
  // (INTEGER FUNCTIONG(3) and INTEGER FUNCTIONA(N), M declare arrays, as
  // in gfortran)
  s::size_t close = matching_paren(tokens, i + 1);
  if (close + 1 != tokens.size()) return;
  for (s::size_t k = i + 2; k < close; k++)
    if (not is_word_token(tokens[k].type) and tokens[k].type != TT::COMMA and
        tokens[k].type != TT::STAR)
      return;
  split(tokens, i, 8, TT::FUNCTION, st, text);
}

// Emits the raw FORMAT specification starting at i as FORMAT_SPEC tokens,
// one per physical-line fragment, and returns the scan state to go on with
// on the next line (FormatScan: the open-paren depth and a Hollerith count
// being read).  Parens inside quoted or Hollerith text do not count.  A
// Hollerith count is a digit run not after a letter, digit or '.', blanks
// in it insignificant (1 0HABCDEFGHIJ), also across lines.  Quoted or
// Hollerith text open at the end of the line is left in open; the blanks
// padding the line to SCMaxCol that it takes follow as a FORMAT_SPEC token
// of their own (ADR-039).
FormatScan Lexer::tokenize_format_spec(
    s::vector<Token>& tokens,
    s::string_view code,
    s::size_t i,
    FormatScan fs,
    int lno,
    int llno,
    OpenLiteral& open)
{
  s::size_t n = code.size();
  Codepoint cp = mConf.codepoint;
  auto spec = [&](s::string_view text) {
    if (not text.empty())
      tokens.push_back(Token{TT::FORMAT_SPEC, lno, llno, text});
  };
  // the line is used up by open text: it and the pad blanks taken
  auto rest_of_line = [&](s::size_t start, s::size_t blanks) {
    spec(code.substr(start));
    spec(keep(s::string(blanks, ' ')));
    return fs;
  };
  auto open_at = [&](TT type, s::size_t start, s::size_t left) {
    open = OpenLiteral{s::string(code.substr(start)), n - start, left, type,
                       lno, llno, code[start], true};
  };

  s::size_t start = s::string_view::npos; // of the current fragment
  s::size_t end = 0; // one past its last non-blank character
  s::size_t count_at = 0; // where the count starts on this line
  if (open.type == TT::CHR_LITERAL) {
    i = quote_end(code, 0, open.delim);
    if (i == s::string_view::npos) return rest_of_line(0, padding(code));
    open = OpenLiteral();
    start = 0;
    end = i;
    fs.after_name = false;
  } else if (open.type == TT::HOLLERITH) {
    HollerithTake take = take_hollerith(open.left, code, padding(code), cp);
    open.left = take.left;
    if (open.left > 0 or take.blanks > 0) {
      if (open.left == 0) open = OpenLiteral();
      return rest_of_line(0, take.blanks);
    }
    open = OpenLiteral();
    start = 0;
    i = end = take.bytes;
    fs.after_name = false;
  }

  while (true) {
    if (start == s::string_view::npos) {
      while (i < n and (code[i] == ' ' or code[i] == '\t' or
                        code[i] == '\f'))
        i++;
      if (i >= n or code[i] == '!') return fs;
      if (fs.depth < 0)
        throw syntax_error(line_msg(lno,
            "unexpected text after FORMAT specification"));
      start = end = i;
    }
    while (i < n and fs.depth >= 0 and code[i] != '!') {
      char ch = code[i];
      if (ch == ' ' or ch == '\t' or ch == '\f') {
        i++;
        continue;
      }
      if (fs.counting and (ch == 'H' or ch == 'h')) {
        fs.counting = false;
        if (fs.count == 0)
          throw syntax_error(line_msg(lno, "invalid Hollerith constant '" +
              s::string(code.substr(count_at)) + "'"));
        s::size_t j = hollerith_end(code, i, fs.count, cp);
        if (j == s::string_view::npos) {
          HollerithTake take =
              take_hollerith(fs.count, code.substr(i + 1), padding(code), cp);
          if (take.left > 0) open_at(TT::HOLLERITH, count_at, take.left);
          return rest_of_line(start, take.blanks);
        }
        i = end = j;
        continue;
      }
      if (is_digit(ch) and (fs.counting or not fs.after_name)) {
        if (not fs.counting) {
          fs.counting = true;
          fs.count = 0;
          count_at = i;
        }
        fs.count = s::min(fs.count * 10 + static_cast<s::size_t>(ch - '0'),
                          MAX_HOLLERITH);
        i = end = i + 1;
        continue;
      }
      fs.counting = false;
      if (ch == '\'' or ch == '"') {
        s::size_t j = char_constant_end(code, i);
        if (j == s::string_view::npos) {
          open_at(TT::CHR_LITERAL, i, 0);
          return rest_of_line(start, padding(code));
        }
        i = end = j;
        fs.after_name = false;
        continue;
      }
      i = end = i + 1;
      fs.after_name = s::isalnum(static_cast<unsigned char>(ch)) or ch == '.';
      if (ch == '(')
        fs.depth++;
      else if (ch == ')' and --fs.depth == 0)
        fs.depth = -1;
    }
    spec(code.substr(start, end - start));
    start = s::string_view::npos;
  }
}

bool Lexer::isCommentLine(s::string_view line) const {
  if (line.empty()) return false;
  char c = line[0];
  return c == 'C' or c == 'c' or c == '*';
}

// A line of blanks, or blanks and a '!' comment not in column 6, is a
// comment line (F77 3.2.1, gfortran): it neither continues nor ends the
// statement before it. A '!' after a label-field TAB is in the code field
// of a tab-format line, so always a comment. A form feed (a page break) is
// a blank here, a vertical tab is not (gfortran).
bool Lexer::is_blank_line(s::string_view line) const {
  s::size_t i = line.find_first_not_of(" \t\f");
  return i == s::string_view::npos or
         (line[i] == '!' and
          (i != static_cast<s::size_t>(mConf.SCSrcCol - 1) or
           label_tab_pos(line) != s::string_view::npos));
}

// A non-tab line with '!' in column 6: after a statement a continuation
// line; before any statement an initial line with no code, which later
// continuation lines continue (gfortran).
bool Lexer::stray_comment(s::string_view line) const {
  if (label_tab_pos(line) != s::string_view::npos) return false;
  s::size_t b = byteOffsetOfCol(line, mConf.SCSrcCol - 1, mConf.codepoint);
  return b < line.size() and line[b] == '!';
}

// Byte offset of a TAB inside the label field (a tab-format line), or npos.
s::size_t Lexer::label_tab_pos(s::string_view line) const {
  s::size_t b = 0;
  for (int col = 0; b < line.size() and col < mConf.SCSrcCol; col++) {
    if (line[b] == '\t') return b;
    b += codepointSize(static_cast<unsigned char>(line[b]), mConf.codepoint);
  }
  return s::string_view::npos;
}

bool Lexer::isContinuationLine(s::string_view line) const {
  // tab format: a nonzero digit right after the label-field TAB
  s::size_t tab = label_tab_pos(line);
  if (tab != s::string_view::npos)
    return tab + 1 < line.size() and line[tab + 1] >= '1' and
           line[tab + 1] <= '9';

  int cont_col = mConf.SCSrcCol - 1;
  Codepoint cp = mConf.codepoint;
  if (static_cast<int>(line.size()) <= cont_col) return false;
  s::size_t byte_cont = byteOffsetOfCol(line, cont_col, cp);
  if (byte_cont >= line.size()) return false;
  char ch = line[byte_cont];
  return ch != ' ' and ch != '0';
}

// A file name after INCLUDE (ADR-038): the line, cut at SCMaxCol unless
// it is in tab format, is INCLUDE 'name' or INCLUDE "name" with blanks
// anywhere outside the name and an optional '!' comment after it, as in
// gfortran, which neither takes a label nor doubles quotes in the name.
s::optional<s::string> Lexer::include_name(s::string_view line) const {
  if (not line.empty() and line.back() == '\r') line.remove_suffix(1);
  if (isCommentLine(line)) return s::nullopt;
  if (label_tab_pos(line) == s::string_view::npos and mConf.line_limit)
    line = line.substr(0, s::min(line.size(),
        byteOffsetOfCol(line, mConf.SCMaxCol + 1, mConf.codepoint)));
  s::size_t i = 0;
  auto blanks = [&]() {
    while (i < line.size() and (line[i] == ' ' or line[i] == '\t')) ++i;
  };
  for (char c : s::string_view("include")) {
    blanks();
    if (i == line.size() or
        s::tolower(static_cast<unsigned char>(line[i])) != c)
      return s::nullopt;
    ++i;
  }
  blanks();
  if (i == line.size() or (line[i] != '\'' and line[i] != '"'))
    return s::nullopt;
  s::size_t close = line.find(line[i], i + 1);
  if (close == s::string_view::npos) return s::nullopt;
  s::string name(line.substr(i + 1, close - i - 1));
  i = close + 1;
  blanks();
  if (i < line.size() and line[i] != '!') return s::nullopt;
  return name;
}

void Lexer::append_eof(s::vector<Token>& tokens) const {
  int lno = tokens.empty() ? 0 : tokens.back().lno;
  int llno = tokens.empty() ? 0 : tokens.back().llno;
  tokens.push_back(Token(TT::END_OF_FILE, lno, llno, s::string_view{}));
}

int Lexer::count_lines(s::string_view source_code) const {
  if (source_code.empty()) return 0;
  int count = 0;
  for (char ch : source_code) {
    if (ch == '\n') count++;
  }
  if (source_code.back() != '\n') count++;
  return count;
}

int Lexer::count_logical_lines(s::string_view source_code) const {
  s::vector<s::string_view> lines = split_lines(source_code);

  int n = static_cast<int>(lines.size());
  int logical_count = 0;
  for (int idx = 0; idx < n; idx++) {
    s::string_view line = lines[idx];
    if (line.empty()) continue;
    if (isCommentLine(line) or is_blank_line(line)) continue;

    bool next_is_cont = false;
    for (int j = idx + 1; j < n; j++) {
      s::string_view next_line = lines[j];
      if (next_line.empty()) continue;
      if (isCommentLine(next_line) or is_blank_line(next_line)) continue;
      next_is_cont = isContinuationLine(next_line);
      break;
    }

    if (not next_is_cont) logical_count++;
  }

  return logical_count;
}

s::vector<Token> Lexer::tokenize(
    s::string_view source_code,
    int start_lno,
    bool unit_start)
{
  s::vector<Token> tokens;
  Codepoint cp = mConf.codepoint;
  int src_col = mConf.SCSrcCol;
  int max_col = mConf.SCMaxCol;
  int label_end = src_col - 1; // label field is [0, src_col - 1)

  s::vector<s::string_view> lines = split_lines(source_code);

  int n = static_cast<int>(lines.size());
  int llno = start_lno;
  FormatScan fmt;    // FORMAT spec state, see tokenize_format_spec
  OpenLiteral open;  // a constant going on on the next line
  Squeezed st;       // the statement being read
  st.unit_start = unit_start;
  bool started = false;  // a code line came before this one
  // the line before is an initial line with no code (stray_comment)
  bool after_stray = false;

  for (int idx = 0; idx < n; idx++) {
    s::string_view line = lines[idx];
    int lno = start_lno + idx;

    if (line.empty()) continue;

    // Comment line, also blanks or a '!' comment only: skip entirely
    if (isCommentLine(line) or is_blank_line(line)) continue;

    // Tab format (DEC/Sun): a TAB in the label field ends it; the code
    // field starts after the TAB (or after a continuation digit) and is not
    // limited by SCMaxCol.
    s::size_t tab = label_tab_pos(line);

    bool cont = isContinuationLine(line);
    // gfortran: "Bad continuation line", "Statement label without
    // statement"; the label field ends at a tab-format TAB
    if (cont and
        line.substr(0, tab != s::string_view::npos
                           ? tab : byteOffsetOfCol(line, label_end, cp))
                .find_first_not_of(' ') != s::string_view::npos)
      throw syntax_error(line_msg(lno, "continuation line with a label"));
    // A '!' in column 6 before any statement starts an initial line with
    // no code (stray_comment); otherwise a continuation line needs one
    // before it, also in an interactive block, which is tokenized alone
    // (gfortran: "Bad continuation line").
    bool empty_initial = cont and not started and stray_comment(line);
    if (empty_initial) cont = false;
    // gfortran also rejects code in column 7 of the first continuation
    // line after it whose column 7 is not a '!'; a TAB there is code
    s::size_t code_start = tab != s::string_view::npos
        ? tab + (cont ? 2 : 1) : byteOffsetOfCol(line, src_col, cp);
    bool col7 = code_start < line.size() and line[code_start] != ' ' and
                line[code_start] != '!';
    if (cont and (not started or (after_stray and col7)))
      throw syntax_error(line_msg(lno, "continuation line without a "
                                       "statement to continue"));
    started = true;
    after_stray = empty_initial or
                  (after_stray and cont and code_start < line.size() and
                   line[code_start] == '!');

    // OOB check: count codepoints in this line; error if > max_col+1.  A
    // '!' comment filling the code field of an initial line may run past
    // it.
    s::size_t first_code = line.find_first_not_of(" \t\f", code_start);
    bool comment_only = empty_initial or
        (not cont and first_code != s::string_view::npos and
         line[first_code] == '!');
    if (tab == s::string_view::npos and mConf.line_limit and
        not comment_only) {
      int cp_count = codepointCount(line, cp);
      if (cp_count > max_col + 1) {
        // Check if content beyond max_col is non-space
        s::size_t byte_past = byteOffsetOfCol(line, max_col + 1, cp);
        bool has_content = false;
        for (s::size_t b = byte_past; b < line.size(); b++) {
          if (line[b] != ' ' and line[b] != '\t') {
            has_content = true;
            break;
          }
        }
        if (has_content) {
          throw oob_error(line_msg(lno,
              "exceeds maximum column " + s::to_string(max_col + 1)));
        }
      }
    }

    // Label field: only for non-continuation lines
    if (not cont) {
      // Label field byte range: [0, byte_offset_of(cont_col))
      s::size_t label_byte_end = tab != s::string_view::npos
          ? tab : byteOffsetOfCol(line, label_end, cp);
      label_byte_end = s::min(label_byte_end, line.size());
      if (label_byte_end > 0) {
        s::string_view label_field = line.substr(0, label_byte_end);
        // Check for non-space chars in label field
        s::size_t ls = label_field.find_first_not_of(' ');
        if (ls != s::string_view::npos) {
          s::size_t le = label_field.find_last_not_of(' ');
          tokens.push_back(Token{
              TT::LABEL, lno, llno,
              label_field.substr(ls, le - ls + 1)});
        }
      }
    }

    // Code field: [src_col, max_col] in codepoints
    s::size_t byte_src = byteOffsetOfCol(line, src_col, cp);
    s::size_t byte_max = byteOffsetOfCol(line, max_col + 1, cp);
    if (tab != s::string_view::npos) {
      byte_src = tab + (cont ? 2 : 1);
      byte_max = line.size();
    } else if (not mConf.line_limit) {
      byte_max = line.size();
    }
    byte_max = s::min(byte_max, line.size());

    // Inline '!' comments end tokenization inside squeeze and
    // tokenize_format_spec, which skip over quoted and Hollerith text.  A
    // constant open on the previous line goes on even in an empty field.
    s::string_view code = byte_src < byte_max and not empty_initial
        ? line.substr(byte_src, byte_max - byte_src) : s::string_view();
    st.llno = llno;
    if (not code.empty() or open.type != TT::UNKNOWN) {
      s::size_t spec = 0;
      if (fmt.depth == 0) spec = squeeze(st, code, lno, open);
      if (fmt.depth != 0 or spec < code.size()) {
        fmt = tokenize_format_spec(
            st.lits, code, spec, fmt, lno, llno, open);
        place(st);
      }
    }

    // Peek ahead: is the next effective (non-comment, non-empty) line a continuation?
    bool next_is_cont = false;
    for (int j = idx + 1; j < n; j++) {
      s::string_view next_line = lines[j];
      if (next_line.empty()) continue;
      if (isCommentLine(next_line) or is_blank_line(next_line)) continue;
      next_is_cont = isContinuationLine(next_line);
      break;
    }

    if (not next_is_cont) {
      check_stop_code(st, open);
      if (open.type != TT::UNKNOWN) {
        close_literal(st.lits, open);
        place(st);
      }
      if (fmt.depth > 0)
        throw syntax_error(line_msg(lno,
            "unbalanced parentheses in FORMAT specification"));
      fmt = FormatScan();
      flush(tokens, st);
      tokens.push_back(Token{TT::NEWLINE, lno, llno, s::string_view{}});
      llno++;
    }
  }

  return tokens;
}

} // namespace f77i
