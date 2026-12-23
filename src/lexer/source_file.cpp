#include <source_file.h>

#include <algorithm>
#include <fstream>
#include <optional>
#include <sstream>
#include <system_error>
#include <exception.h>
#include <lexer.h>

namespace f77i {

namespace {

// nullopt when the file cannot be opened
s::optional<s::string> read_file(const s::filesystem::path& path) {
  s::ifstream file(path);
  if (not file.is_open()) return s::nullopt;
  s::ostringstream ss;
  ss << file.rdbuf();
  return ss.str();
}

s::filesystem::path canonical_path(const s::filesystem::path& path) {
  s::error_code ec;
  s::filesystem::path canonical = s::filesystem::weakly_canonical(path, ec);
  return ec ? path : canonical;
}

} // namespace

SourceFile::SourceFile(s::filesystem::path path, const Config& conf)
    : SourceBase(conf), mPath(s::move(path)), mContent(), mMap() {
  mMap.files.push_back(mPath.string());
  // an unreadable main file reads as empty (main checks it opens)
  s::vector<s::filesystem::path> open;
  splice(mPath, 0, open);
  tokenize();
}

SourceFile::SourceFile(const SourceFile& other)
    : SourceBase(other.mConf), mPath(other.mPath), mContent(other.mContent),
      mMap(other.mMap) {
  tokenize();
}

void SourceFile::tokenize() {
  Lexer lexer(mConf, &mMap);
  mTokens = lexer.tokenize(mContent);
  lexer.append_eof(mTokens);
  mTexts = lexer.take_texts();
}

// Appends the lines of file, mMap.files[index], to mContent and mMap.lines,
// each INCLUDE line replaced by the lines of the file it names. open holds
// the files being spliced, outermost first; the caller has checked that
// file can be read.
void SourceFile::splice(
    const s::filesystem::path& file,
    s::uint32_t index,
    s::vector<s::filesystem::path>& open)
{
  s::string text = read_file(file).value_or(s::string());
  // gfortran drops every CR, so CRLF files read as LF ones (ADR-040)
  s::erase(text, '\r');
  open.push_back(canonical_path(file));
  Lexer lexer(mConf);
  s::string_view rest(text);
  for (s::uint32_t line = 1; not rest.empty(); ++line) {
    s::size_t nl = rest.find('\n');
    s::string_view code = rest.substr(0, nl);
    rest = nl == s::string_view::npos ? s::string_view() : rest.substr(nl + 1);
    s::optional<s::string> name = lexer.include_name(code);
    if (not name) {
      mContent.append(code);
      mContent += '\n';
      mMap.lines.push_back(LineOrigin{index, line});
      continue;
    }
    s::string at = mMap.where(LineOrigin{index, line});
    s::filesystem::path found = find_include(*name);
    if (found.empty())
      throw syntax_error(at + ": cannot open included file '" + *name + "'");
    if (s::ranges::find(open, canonical_path(found)) != open.end())
      throw syntax_error(at + ": file '" + *name +
                         "' is included recursively");
    // found but unreadable (gfortran: Cannot open included file)
    if (not s::ifstream(found).is_open())
      throw syntax_error(at + ": cannot open included file '" + *name + "'");
    splice(found, file_index(found), open);
  }
  open.pop_back();
}

// The index of file in mMap.files, added on its first INCLUDE.
s::uint32_t SourceFile::file_index(const s::filesystem::path& file) {
  s::string name = file.string();
  auto it = s::ranges::find(mMap.files, name);
  if (it == mMap.files.end()) it = mMap.files.insert(it, s::move(name));
  return static_cast<s::uint32_t>(it - mMap.files.begin());
}

// As gfortran: the main file's directory (not the including file's), then
// each -I path in order.
s::filesystem::path SourceFile::find_include(s::string_view name) const {
  s::filesystem::path relative(name);
  s::vector<s::filesystem::path> dirs;
  if (relative.is_absolute())
    dirs.emplace_back();
  else {
    dirs.push_back(mPath.parent_path());
    for (const s::string& dir : mConf.include_paths)
      dirs.emplace_back(dir);
  }
  for (const s::filesystem::path& dir : dirs) {
    s::filesystem::path candidate = dir.empty() ? relative : dir / relative;
    s::error_code ec;
    if (not name.empty() and s::filesystem::is_regular_file(candidate, ec))
      return candidate;
  }
  return {};
}

} // namespace f77i
