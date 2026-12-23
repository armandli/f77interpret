#include <interactive_source_file.h>

#include <algorithm>
#include <string>
#include <exception.h>
#include <lexer.h>

namespace f77i {

InteractiveSourceFile::InteractiveSourceFile(const Config& conf)
    : SourceBase(conf), mLines(), mNextLno(0), mContentCache(), mContentDirty(true) {}

void InteractiveSourceFile::append(s::string_view text) {
  reject_include(text);
  s::string block(text);
  if (block.empty() || block.back() != '\n')
    block += '\n';
  mLines.push_back(s::move(block));
  const s::string& stable_ref = mLines.back();
  Lexer lexer(mConf);
  s::vector<Token> new_tokens = lexer.tokenize(stable_ref, mNextLno);
  mNextLno += lexer.count_lines(stable_ref);
  for (auto& tok : new_tokens)
    mTokens.push_back(tok);
  mContentDirty = true;
}

// INCLUDE is not supported in interactive mode (ADR-038); throws before
// anything of the block is kept.
void InteractiveSourceFile::reject_include(s::string_view text) const {
  Lexer lexer(mConf);
  int lno = mNextLno;
  for (s::size_t pos = 0; pos < text.size(); ++lno) {
    s::size_t nl = s::min(text.find('\n', pos), text.size());
    if (lexer.include_name(text.substr(pos, nl - pos)))
      throw syntax_error("line " + s::to_string(lno + 1) +
                         ": INCLUDE is not supported in interactive mode");
    pos = nl + 1;
  }
}

const s::string& InteractiveSourceFile::content() const {
  if (mContentDirty) {
    mContentCache.clear();
    for (const auto& line : mLines)
      mContentCache += line;
    mContentDirty = false;
  }
  return mContentCache;
}

} // namespace f77i
