#include <interactive_source_file.h>

#include <algorithm>
#include <string>
#include <exception.h>
#include <lexer.h>

namespace f77i {

InteractiveSourceFile::InteractiveSourceFile(const Config& conf)
    : SourceBase(conf), mLines(), mNextLno(0), mContentCache(), mContentDirty(true) {}

void InteractiveSourceFile::append(s::string_view text) {
  s::string block(text);
  // CRs are dropped as in a source file (ADR-040)
  s::erase(block, '\r');
  if (block.empty() || block.back() != '\n')
    block += '\n';
  Lexer lexer(mConf);
  // the block's lines are counted even when it fails, so that later
  // blocks keep naming their input lines
  int start = mNextLno;
  mNextLno += lexer.count_lines(block);
  reject_include(block, start);
  mLines.push_back(s::move(block));
  const s::string& stable_ref = mLines.back();
  s::vector<Token> new_tokens = lexer.tokenize(stable_ref, start);
  for (auto& tok : new_tokens)
    mTokens.push_back(tok);
  mTexts.splice(mTexts.end(), lexer.take_texts());
  mContentDirty = true;
}

// INCLUDE is not supported in interactive mode (ADR-038); throws before
// anything of the block is kept. start is the block's first line.
void InteractiveSourceFile::reject_include(
    s::string_view text, int start) const
{
  Lexer lexer(mConf);
  int lno = start;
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
