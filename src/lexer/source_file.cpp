#include <source_file.h>

#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <alias.h>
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
  splice();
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

// Appends the lines of the main file to mContent and mMap.lines, each
// INCLUDE line replaced by the lines of the file it names, recursively. An
// explicit stack of the files being spliced, outermost first, stands in for
// recursion: gfortran accepts INCLUDE chains thousands of files deep
// (ADR-038, ADR-045).
void SourceFile::splice() {
  struct Frame {
    s::string text;
    s::string canonical;  // the key of the file in open
    s::size_t pos;        // where the next line of text starts
    s::uint32_t index;    // the file's index in mMap.files
    s::uint32_t line;     // 1-based number of the next line
  };
  // the files on the stack: an INCLUDE of one of them is recursive
  uset<s::string> open;
  // index in mMap.files of each file, added on its first INCLUDE
  umap<s::string, s::uint32_t> indexes{{mPath.string(), 0}};
  s::vector<Frame> stack;
  auto push = [&](
      const s::filesystem::path& file,
      s::string canonical,
      s::uint32_t index)
  {
    s::string text = read_file(file).value_or(s::string());
    // gfortran drops every CR, so CRLF files read as LF ones (ADR-040)
    s::erase(text, '\r');
    open.insert(canonical);
    stack.push_back(Frame{s::move(text), s::move(canonical), 0, index, 1});
  };
  // an unreadable main file reads as empty (main checks it opens)
  push(mPath, canonical_path(mPath).string(), 0);
  Lexer lexer(mConf);
  while (not stack.empty()) {
    Frame& frame = stack.back();
    if (frame.pos >= frame.text.size()) {
      open.erase(frame.canonical);
      stack.pop_back();
      continue;
    }
    s::string_view rest = s::string_view(frame.text).substr(frame.pos);
    s::size_t nl = rest.find('\n');
    s::string_view code = rest.substr(0, nl);
    frame.pos = nl == s::string_view::npos ? frame.text.size()
                                           : frame.pos + nl + 1;
    LineOrigin origin{frame.index, frame.line++};
    s::optional<s::string> name = lexer.include_name(code);
    if (not name) {
      mContent.append(code);
      mContent += '\n';
      mMap.lines.push_back(origin);
      continue;
    }
    s::string at = mMap.where(origin);
    s::filesystem::path found = find_include(*name);
    if (found.empty())
      throw syntax_error(at + ": cannot open included file '" + *name + "'");
    s::string canonical = canonical_path(found).string();
    if (open.contains(canonical))
      throw syntax_error(at + ": file '" + *name +
                         "' is included recursively");
    // found but unreadable (gfortran: Cannot open included file)
    if (not s::ifstream(found).is_open())
      throw syntax_error(at + ": cannot open included file '" + *name + "'");
    auto [it, added] = indexes.try_emplace(
        found.string(), static_cast<s::uint32_t>(mMap.files.size()));
    if (added) mMap.files.push_back(it->first);
    // frame is not used past this point: push may move it
    push(found, s::move(canonical), it->second);
  }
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
