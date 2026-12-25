#include <format_code.h>

#include <utility>

namespace f77i {

namespace {

// What libgfortran rejects when a statement uses the format, although the
// compiler accepts it in a FORMAT statement; empty if nothing.
s::string use_error(s::string_view spec, const s::vector<FormatItem>& items) {
  for (const FormatItem& item : items) {
    bool integer = item.kind == FD::I or item.kind == FD::B or
                   item.kind == FD::O or item.kind == FD::Z;
    if (integer and item.width != 0 and item.digits > item.width)
      return "the edit descriptor " + format_items_text(spec, {&item, 1}) +
             " has more digits than its width";
  }
  return {};
}

} // namespace

FormatCode::FormatCode(s::string_view spec, s::vector<FormatItem> parsed)
  : items(s::move(parsed)), text(), source(spec), error(use_error(spec, items))
{
  s::uint32_t end = 0;          // of the last group not within another
  for (s::uint32_t i = 0; i < items.size(); ++i) {
    FormatItem& item = items[i];
    if (item.kind == FD::GROUP) {
      if (i < end) continue;
      reversion = i;
      end = i + 1 + item.length;
      continue;
    }
    if (item.kind != FD::TEXT and item.kind != FD::HOLLERITH) continue;
    s::string_view chars = spec.substr(item.offset, item.length);
    item.offset = static_cast<s::uint32_t>(text.size());
    if (item.kind == FD::HOLLERITH) {
      text += chars;
    } else {
      for (s::size_t at = 1; at + 1 < chars.size(); ++at) {
        if (chars[at] == chars.front()) ++at;
        text += chars[at];
      }
    }
    item.length = static_cast<s::uint32_t>(text.size()) - item.offset;
  }
}

FormatCode::FormatCode(s::string_view spec) {
  s::size_t size = 0;
  auto parsed = parse_format(spec, FormatSource::RUN_TIME, &size);
  if (parsed) {
    *this = FormatCode(spec, s::move(*parsed));
    source = spec.substr(0, size);
  } else {
    error = s::move(parsed.error());
  }
}

const FormatItem* FormatWalker::next_item() {
  while (true) {
    while (not mGroups.empty() and mIndex == mGroups.back().end) {
      if (--mGroups.back().left == 0) mGroups.pop_back();
      else mIndex = mGroups.back().begin;
    }
    if (mIndex == mCode->items.size()) return nullptr;
    const FormatItem& item = mCode->items[mIndex++];
    if (item.kind != FD::GROUP) {
      mLeft = item.repeat - 1;
      return &item;
    }
    mGroups.push_back(Group{mIndex, mIndex + item.length, item.repeat});
  }
}

} // namespace f77i
