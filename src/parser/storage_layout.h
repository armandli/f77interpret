#ifndef F77INTERPRET_PARSER_STORAGE_LAYOUT_H
#define F77INTERPRET_PARSER_STORAGE_LAYOUT_H

#include <cstddef>
#include <cstdint>

#include <compare>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <alias.h>

namespace f77i {

// Where the names of a unit lie that share storage by COMMON and EQUIVALENCE,
// byte for byte as gfortran places them, except for items below the lower
// bound of an array, whose offsets gfortran makes positive (ADR-054). The
// parser uses it to report what cannot be laid out, the compiler for the
// offsets. Names are given by views, which the caller keeps; ids count from 0.
struct StorageLayout {
  static constexpr s::uint32_t NONE = UINT32_MAX;

  struct Name {
    s::string_view text;
    s::int64_t size;          // bytes
    s::int64_t offset = 0;    // in its area
    s::uint32_t align;
    s::uint32_t area = NONE;  // a block, or after these an area of the unit
    s::uint32_t block = NONE;         // the block it is a member of
    s::uint32_t item = NONE;  // its last one in the source
    s::uint32_t group = NONE; // the one that placed it
  };

  // What is wrong, and the EQUIVALENCE group to report it at. Offsets too
  // large to compute with make an error without a message.
  struct Error {
    s::string message;
    s::uint32_t group;
  };

  s::uint32_t add_block(s::string_view text) {
    mBlocks.push_back(Block{text, {}});
    return static_cast<s::uint32_t>(mBlocks.size() - 1);
  }
  s::uint32_t add_name(
      s::string_view text,
      s::uint64_t size,
      s::uint64_t align)
  {
    mNames.push_back(Name{text, static_cast<s::int64_t>(size), 0,
                          static_cast<s::uint32_t>(align)});
    return static_cast<s::uint32_t>(mNames.size() - 1);
  }
  // the next variable of a COMMON block
  void add_member(s::uint32_t block, s::uint32_t name) {
    mBlocks[block].members.push_back(name);
    mNames[name].block = block;
  }
  void add_group() { mGroups.push_back(Group{mItems.size(), false}); }
  // an item of the last group, offset bytes after the start of name
  void add_item(s::uint32_t name, s::int64_t offset) {
    auto group = static_cast<s::uint32_t>(mGroups.size() - 1);
    mItems.push_back(Item{offset, name, group, mNames[name].item});
    mNames[name].item = static_cast<s::uint32_t>(mItems.size() - 1);
  }

  // Places every name, after the last of them was added.
  s::optional<Error> lay_out();
  const Name& name(s::uint32_t id) const { return mNames[id]; }
  // bytes of each area: the blocks, then those of the unit
  const s::vector<s::int64_t>& sizes() const { return mSizes; }

protected:
  struct Item {
    s::int64_t offset;
    s::uint32_t name;
    s::uint32_t group;
    s::uint32_t next;         // of the same name, before this one
  };
  struct Group {
    s::size_t first;          // its items go up to the next one's first
    bool joined;              // its names are placed
  };
  struct Block {
    s::string_view text;
    s::vector<s::uint32_t> members;
  };
  // A name in a segment. gfortran sorts them by offset, then size, the last
  // one placed first among equals.
  struct Key {
    auto operator<=>(const Key&) const = default;

    s::int64_t offset;
    s::int64_t size;
    s::int64_t order;
    s::uint32_t name;
  };

  s::optional<Error> lay_out_block(s::uint32_t block);
  void place(s::uint32_t name, s::int64_t offset, s::uint32_t group);
  s::optional<Error> grow();
  s::optional<Error> join(const Key& at, s::uint32_t group);
  s::pair<s::int64_t, s::optional<Error>> align_segment() const;
  void move_segment(s::int64_t distance);
  s::string block_text(s::uint32_t block) const {
    s::string_view text = mBlocks[block].text;
    return text.empty() ? s::string("blank COMMON")
                        : "COMMON /" + s::string(text) + "/";
  }
  s::uint32_t group_of(const Name& name) const {
    return name.group != NONE or name.item == NONE ? name.group
                                                   : mItems[name.item].group;
  }

private:
  s::vector<Name> mNames;
  s::vector<Item> mItems;
  s::vector<Group> mGroups;
  s::vector<Block> mBlocks;
  s::vector<s::int64_t> mSizes;
  // the segment being placed: a name and all that EQUIVALENCE joins to it
  s::set<Key> mSegment;
  s::set<Key> mWaiting;         // of these, those whose groups are to be joined
  s::uint32_t mArea = 0;
};

} // namespace f77i

#endif // F77INTERPRET_PARSER_STORAGE_LAYOUT_H
