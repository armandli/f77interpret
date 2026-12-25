#ifndef F77INTERPRET_INTERP_FORMAT_CODE_H
#define F77INTERPRET_INTERP_FORMAT_CODE_H

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <alias.h>
#include <format.h>

namespace f77i {

// Whether a descriptor edits an item of the I/O list.
constexpr bool is_data(FD kind) { return kind >= FD::I and kind <= FD::A; }

// A format ready for use by I/O statements. It keeps no reference to the
// specification it was made from.
struct FormatCode {
  FormatCode() = default;
  // the parsed items of the specification spec
  FormatCode(s::string_view spec, s::vector<FormatItem> parsed);
  // parses a specification known at run time only; text after it is ignored
  explicit FormatCode(s::string_view spec);

  // Whether text begins with the specification this was parsed from, so
  // that it would give the same again.
  bool is_from(s::string_view text) const {
    return not source.empty() and text.starts_with(source);
  }

  s::vector<FormatItem> items;
  // the characters of all TEXT and HOLLERITH items, whose offset and length
  // refer to it: quotes are gone
  s::string text;
  s::string source;             // the specification; empty: not a valid one
  s::string error;              // of a format that is not valid
  s::uint32_t reversion = 0;    // index of the item where reversion goes on:
                                // the last group not within another, if any
};

// Walks the items of a format in the order an I/O statement uses them:
// repeat counts, groups and reversion, for input and output alike.
struct FormatWalker {
  void start(const FormatCode& code) {
    mCode = &code;
    mIndex = 0;
    mLeft = 0;
    mGroups.clear();
  }
  // The next item that is no group, as often as its repeat count says;
  // nullptr at the end of the format.
  const FormatItem* next() {
    if (mLeft == 0) return next_item();
    --mLeft;
    return &mCode->items[mIndex - 1];
  }
  // Goes back to where reversion goes on.
  void revert() { mIndex = mCode->reversion; }

private:
  // a group being repeated
  struct Group {
    s::uint32_t begin;
    s::uint32_t end;
    s::int32_t left;
  };

  const FormatItem* next_item();

  const FormatCode* mCode = nullptr;
  s::vector<Group> mGroups;
  s::uint32_t mIndex = 0;       // of the item after the last one
  s::int32_t mLeft = 0;         // repetitions of the last one still to come
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_FORMAT_CODE_H
