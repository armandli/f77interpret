#include <storage_layout.h>

#include <algorithm>

#include <parser_util.h>

namespace f77i {

namespace {

// Offsets past this are not computed: with items of at most 2**40 bytes
// (Parser) their sums stay within 64 bits.
constexpr s::int64_t MAX_OFFSET = s::int64_t{1} << 48;

} // namespace

s::optional<StorageLayout::Error> StorageLayout::lay_out() {
  mSizes.assign(mBlocks.size(), 0);
  for (s::uint32_t block = 0; block < mBlocks.size(); ++block)
    if (auto error = lay_out_block(block)) return error;
  // gfortran goes through the groups from the last to the first
  for (s::size_t group = mGroups.size(); group-- > 0;) {
    if (mGroups[group].joined) continue;
    mArea = static_cast<s::uint32_t>(mSizes.size());
    place(mItems[mGroups[group].first].name, 0, NONE);
    if (auto error = grow()) return error;
    auto [distance, error] = align_segment();
    if (error) return error;
    // the area starts at the last multiple of 8 before its first name
    s::int64_t start = mSegment.begin()->offset + distance;
    move_segment(distance - (start - (start & 7)));
  }
  return s::nullopt;
}

// A variable that a group has placed already must be where the block has it.
s::optional<StorageLayout::Error> StorageLayout::lay_out_block(
    s::uint32_t block)
{
  mArea = block;
  mSizes[block] = 0;
  s::int64_t end = 0;
  for (s::uint32_t id : mBlocks[block].members) {
    const Name& member = mNames[id];
    if (member.area != NONE) {
      s::int64_t align = member.align;
      end = (end + align - 1) & -align;
      if (member.offset != end)
        return Error{"EQUIVALENCE of " + quoted(member.text) +
                     " does not match the ordering of " + block_text(block),
                     group_of(member)};
    } else {
      place(id, end, NONE);
      if (auto error = grow()) return error;
      const Name& first = mNames[mSegment.begin()->name];
      if (first.offset < 0)
        return Error{"EQUIVALENCE of " + quoted(first.text) + " extends " +
                     block_text(block) + " before its first element",
                     group_of(first)};
      auto [distance, error] = align_segment();
      if (error) return error;
      move_segment(distance);
      end += distance;
    }
    end += member.size;
    if (end > MAX_OFFSET) return Error{{}, NONE};
  }
  return s::nullopt;
}

void StorageLayout::place(
    s::uint32_t id,
    s::int64_t offset,
    s::uint32_t group)
{
  Name& name = mNames[id];
  name.area = mArea;
  name.offset = offset;
  name.group = group;
  Key key{offset, name.size, -static_cast<s::int64_t>(mSegment.size()), id};
  mSegment.insert(key);
  if (name.item != NONE) mWaiting.insert(key);
}

// Adds what the groups join to the segment's first name. gfortran walks
// through the sorted segment while it grows, and again while that adds
// names; the order decides between equal keys, and so on what aligns.
s::optional<StorageLayout::Error> StorageLayout::grow() {
  Key at = *mSegment.begin();
  while (not mWaiting.empty()) {
    auto next = mWaiting.lower_bound(at);
    if (next == mWaiting.end()) next = mWaiting.begin();
    at = *next;
    mWaiting.erase(next);
    for (s::uint32_t i = mNames[at.name].item; i != NONE; i = mItems[i].next)
      if (not mGroups[mItems[i].group].joined)
        if (auto error = join(at, mItems[i].group)) return error;
  }
  return s::nullopt;
}

// Places the other names of the group by the first item of the one at at.
s::optional<StorageLayout::Error> StorageLayout::join(
    const Key& at,
    s::uint32_t group)
{
  mGroups[group].joined = true;
  s::size_t begin = mGroups[group].first;
  s::size_t end = group + 1 < mGroups.size() ? mGroups[group + 1].first
                                             : mItems.size();
  s::size_t own = begin;
  while (mItems[own].name != at.name)
    ++own;
  for (s::size_t i = begin; i < end; ++i) {
    if (i == own) continue;
    const Item& item = mItems[i];
    const Name& name = mNames[item.name];
    if (name.block != NONE and name.block != mArea)
      return Error{"EQUIVALENCE joins " + block_text(mArea) + " and " +
                   block_text(name.block), group};
    s::int64_t offset = at.offset + mItems[own].offset - item.offset;
    if (offset > MAX_OFFSET or offset < -MAX_OFFSET) return Error{{}, NONE};
    if (name.area == NONE) {
      place(item.name, offset, group);
    } else if (name.offset != offset) {
      s::string_view text = mNames[at.name].text;
      return Error{"inconsistent EQUIVALENCE of " +
                   quoted(own < i ? text : name.text) + " and " +
                   quoted(own < i ? name.text : text), group};
    }
  }
  return s::nullopt;
}

// How far the segment must move to align its names. As in gfortran, a name
// is compared only with the alignment of the one before it, so a REAL may
// lie at an odd offset within a CHARACTER variable, and a second misaligned
// one moves the segment again.
s::pair<s::int64_t, s::optional<StorageLayout::Error>>
StorageLayout::align_segment() const {
  s::int64_t distance = 0;
  s::int64_t before = 1;
  for (const Key& key : mSegment) {
    const Name& name = mNames[key.name];
    s::int64_t align = name.align;
    if ((key.offset & (align - 1)) != 0) {
      s::int64_t missing = align - ((key.offset + distance) & (align - 1));
      if ((missing & (before - 1)) != 0)
        return {0, Error{"EQUIVALENCE of " + quoted(name.text) +
                         " violates the alignment of its type",
                         group_of(name)}};
      distance += missing;
    }
    before = align;
  }
  return {distance, s::nullopt};
}

// Moves the finished segment by distance bytes and counts it for its area.
void StorageLayout::move_segment(s::int64_t distance) {
  if (mArea == mSizes.size()) mSizes.push_back(0);
  s::int64_t& size = mSizes[mArea];
  for (const Key& key : mSegment) {
    s::int64_t& offset = mNames[key.name].offset;
    offset += distance;
    size = s::max(size, offset + key.size);
  }
  mSegment.clear();
}

} // namespace f77i
