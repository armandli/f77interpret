#include <native_env.h>

#include <cstring>

#include <algorithm>

#include <arith.h>

namespace f77i {

s::int64_t Target::integer(s::int64_t i) const {
  return load_int(data + i * size, static_cast<s::size_t>(size));
}

void Target::set_integer(s::int64_t value, s::int64_t i) const {
  if (data != nullptr)
    store_int(data + i * size, static_cast<s::size_t>(size), value);
}

void Target::set_integers(s::span<const s::int64_t> values) const {
  for (s::size_t i = 0; i < values.size(); ++i)
    set_integer(values[i], static_cast<s::int64_t>(i));
}

void Target::set_text(s::string_view text) const {
  if (data == nullptr) return;
  auto length = static_cast<s::size_t>(size);
  text = text.substr(0, length);
  s::copy(text.begin(), text.end(), data);
  s::memset(data + text.size(), ' ', length - text.size());
}

} // namespace f77i
