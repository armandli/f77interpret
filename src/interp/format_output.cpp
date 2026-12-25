#include <format_output.h>

#include <cstring>

#include <algorithm>
#include <charconv>
#include <string>

#include <real_text.h>

namespace f77i {

void FormatOutput::begin(RecordWriter& out, const FormatCode& code) {
  start(out);
  mCode = &code;
  mNext = nullptr;
  mScale = 0;
  mMoved = mPlus = mReverts = mReverted = false;
  if (not code.error.empty()) return fail(IoError::FORMAT, code.error);
  mWalker.start(code);
  advance(false);
}

// ------------------------------------------------------------------
// the format
// ------------------------------------------------------------------

const FormatItem* FormatOutput::descriptor() {
  if (failed()) return nullptr;
  if (mNext == nullptr or mReverted) advance(true);
  if (failed()) return nullptr;
  move();
  return mNext;
}

void FormatOutput::advance(bool item) {
  if (mReverted and item) {
    mReverted = false;
    next_record();
    if (failed() or mNext != nullptr) return;
  }
  while (not failed()) {
    const FormatItem* next = mWalker.next();
    if (next == nullptr) {
      if (not mReverts) {
        if (item)
          fail(IoError::FORMAT, "the format has no edit descriptor for an "
               "item of the output list");
        // gfortran begins again with the first item
        mWalker.start(*mCode);
        return;
      }
      mWalker.revert();
      mReverts = false;
      mReverted = true;
      if (not item) return;
      mReverted = false;
      next_record();
      continue;
    }
    if (is_data(next->kind)) {
      mReverts = true;
      mNext = next;
      return;
    }
    if (next->kind == FD::COLON) {
      if (not item) return;
      continue;
    }
    control(*next);
  }
}

// An item that edits none of the list.
void FormatOutput::control(const FormatItem& item) {
  s::size_t at = mMoved ? mTarget : mOut->position();
  auto distance = static_cast<s::size_t>(s::max(item.width, 0));
  switch (item.kind) {
  case FD::X: case FD::TR:
    mTarget = at + distance;
    mBlanks = mTarget < mOut->length() ? distance : 0;
    mMoved = true;

  break; case FD::TL:
    mTarget = at - s::min(at, distance);
    mBlanks = 0;
    mMoved = true;

  break; case FD::T:
    mTarget = distance - 1;
    mBlanks = 0;
    mMoved = true;

  break; case FD::SLASH:
    next_record();

  break; case FD::S: case FD::SS:
    mPlus = false;

  break; case FD::SP:
    mPlus = true;

  break; case FD::P:
    mScale = item.width;

  break; case FD::DOLLAR:
    mOut->keep_open();

  break; case FD::TEXT: case FD::HOLLERITH: {
    char* to = place(item.length);
    if (to != nullptr)
      s::memcpy(to, mCode->text.data() + item.offset, item.length);
  }

  break; default:
    break;                      // BN and BZ matter for input only
  }
}

void FormatOutput::next_record() {
  mMoved = false;
  if (not mOut->next_record()) fail_file();
}

bool FormatOutput::move() {
  if (not mMoved) return true;
  bool blank = mBlanks != 0 and mTarget >= mOut->position() + mBlanks;
  if (not mOut->move_to(mTarget)) return false;
  if (blank) mOut->blank(mBlanks);
  mMoved = false;
  return true;
}

char* FormatOutput::place(s::size_t size) {
  if (not failed() and not move()) fail_record(mTarget + size);
  return take(size);
}

void FormatOutput::wrong_item(const FormatItem& item, s::string_view type) {
  fail(IoError::FORMAT, "the edit descriptor " +
       format_items_text({}, {&item, 1}) + " does not take " +
       s::string(type) + " item");
}

// ------------------------------------------------------------------
// items
// ------------------------------------------------------------------

void FormatOutput::integer(s::int64_t value, s::size_t size) {
  const FormatItem* item = descriptor();
  if (item == nullptr) return;
  mNext = nullptr;
  auto bits = static_cast<s::uint64_t>(value);
  if (size < 8) bits &= (s::uint64_t{1} << (8 * size)) - 1;
  if (item->kind == FD::I or item->kind == FD::G) put_integer(*item, value);
  else if (item->kind == FD::L) put_logical(*item, value != 0);
  else if (not put_bits(*item, bits, size)) wrong_item(*item, "an INTEGER");
  advance(false);
}

void FormatOutput::logical(bool value, s::size_t size) {
  const FormatItem* item = descriptor();
  if (item == nullptr) return;
  mNext = nullptr;
  if (item->kind == FD::L or item->kind == FD::G) put_logical(*item, value);
  else if (not put_bits(*item, value ? 1 : 0, size))
    wrong_item(*item, "a LOGICAL");
  advance(false);
}

void FormatOutput::real_item(
    double value,
    s::uint64_t bits,
    s::size_t size)
{
  const FormatItem* item = descriptor();
  if (item == nullptr) return;
  mNext = nullptr;
  bool number = item->kind >= FD::F and item->kind <= FD::G;
  if (number) {
    RealEdit edit{item->width, item->digits, item->exponent, mScale,
                  item->kind, mPlus, static_cast<s::uint8_t>(size)};
    // G0 has as many digits as the value's kind needs
    if (edit.kind != FD::G or edit.width != 0)
      edit.digits = s::max(edit.digits, 0);
    // the e of Dw.dEe has no effect (ADR-051)
    if (edit.kind == FD::D) edit.exponent = -1;
    RealText text(value, edit);
    if (not text.is_valid())
      return fail(IoError::FORMAT, "the scale factor " +
                  s::to_string(mScale) + " is out of range for the edit "
                  "descriptor " + format_items_text({}, {item, 1}));
    char* to = place(text.size());
    if (to != nullptr) text.put(to);
  } else if (item->kind == FD::L) {
    put_logical(*item, bits != 0);
  } else if (not put_bits(*item, bits, size)) {
    wrong_item(*item, "a REAL");
  }
  advance(false);
}

void FormatOutput::text(s::string_view value) {
  const FormatItem* item = descriptor();
  if (item == nullptr) return;
  mNext = nullptr;
  s::uint64_t first = value.empty()
      ? 0 : static_cast<unsigned char>(value.front());
  if (item->kind == FD::A or item->kind == FD::G) put_text(*item, value);
  else if (item->kind == FD::L) put_logical(*item, first != 0);
  else if (not put_bits(*item, first, 1)) wrong_item(*item, "a CHARACTER");
  advance(false);
}

// Digits right-justified in a field, at least least of them; width 0: as
// wide as needed.
void FormatOutput::put_number(
    s::string_view digits,
    char sign,
    s::int32_t width,
    s::int32_t least)
{
  auto count = static_cast<s::int64_t>(digits.size());
  if (least == 0 and digits == "0") {
    count = 0;
    sign = '\0';
  }
  s::int64_t zeros = s::max<s::int64_t>(least - count, 0);
  s::int64_t size = count + zeros + (sign != '\0' ? 1 : 0);
  s::int64_t field = width != 0 ? width : s::max<s::int64_t>(size, 1);
  char* to = place(static_cast<s::size_t>(field));
  if (to == nullptr) return;
  if (size > field) {
    s::memset(to, '*', static_cast<s::size_t>(field));
    return;
  }
  s::memset(to, ' ', static_cast<s::size_t>(field - size));
  to += field - size;
  if (sign != '\0') *to++ = sign;
  s::memset(to, '0', static_cast<s::size_t>(zeros));
  s::memcpy(to + zeros, digits.data(), static_cast<s::size_t>(count));
}

void FormatOutput::put_integer(const FormatItem& item, s::int64_t value) {
  char digits[24];
  auto size = value < 0 ? 0 - static_cast<s::uint64_t>(value)
                        : static_cast<s::uint64_t>(value);
  char* last = s::to_chars(digits, digits + sizeof digits, size).ptr;
  // the digits of Gw.d are for REAL values
  put_number({digits, static_cast<s::size_t>(last - digits)},
             value < 0 ? '-' : mPlus ? '+' : '\0', item.width,
             item.kind == FD::I ? item.digits : 1);
}

bool FormatOutput::put_bits(
    const FormatItem& item,
    s::uint64_t bits,
    s::size_t size)
{
  if (item.kind == FD::A) {
    char bytes[8];
    s::memcpy(bytes, &bits, sizeof bytes);
    put_text(item, {bytes, size});
    return true;
  }
  int base = item.kind == FD::B ? 2 : item.kind == FD::O ? 8
           : item.kind == FD::Z ? 16 : 0;
  if (base == 0) return false;
  char digits[64];
  char* last = s::to_chars(digits, digits + sizeof digits, bits, base).ptr;
  s::transform(digits, last, digits, [](char c) {
    return c >= 'a' ? static_cast<char>(c - 'a' + 'A') : c;
  });
  put_number({digits, static_cast<s::size_t>(last - digits)}, '\0',
             item.width, item.digits);
  return true;
}

void FormatOutput::put_logical(const FormatItem& item, bool value) {
  auto width = static_cast<s::size_t>(s::max(item.width, 1));
  char* to = place(width);
  if (to == nullptr) return;
  s::memset(to, ' ', width - 1);
  to[width - 1] = value ? 'T' : 'F';
}

// The first characters of a value longer than the field, blanks before a
// shorter one.
void FormatOutput::put_text(const FormatItem& item, s::string_view value) {
  s::size_t width = item.width > 0 ? static_cast<s::size_t>(item.width)
                                   : value.size();
  s::size_t shown = s::min(width, value.size());
  char* to = place(width);
  if (to == nullptr) return;
  s::memset(to, ' ', width - shown);
  // the value may be a part of the internal file
  s::memmove(to + (width - shown), value.data(), shown);
}

} // namespace f77i
