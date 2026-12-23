#ifndef F77INTERPRET_LEXER_SOURCE_FILE_H
#define F77INTERPRET_LEXER_SOURCE_FILE_H

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#include <alias.h>
#include <config.h>
#include <source_base.h>
#include <source_map.h>

namespace f77i {

// A fixed-form source file with its INCLUDE lines replaced by the lines of
// the files they name (ADR-038), searched in the main file's directory and
// then in each Config::include_paths entry. content() is the spliced text;
// a missing or recursive include throws syntax_error.
struct SourceFile : SourceBase {
  SourceFile(s::filesystem::path path, const Config& conf);
  SourceFile(const SourceFile& other);

  s::filesystem::path filename() const { return mPath; }
  const s::string& content() const override { return mContent; }
  const SourceMap& source_map() const { return mMap; }

protected:
  void tokenize();
  void splice(const s::filesystem::path& file, s::uint32_t index,
              s::vector<s::filesystem::path>& open);
  s::filesystem::path find_include(s::string_view name) const;
  s::uint32_t file_index(const s::filesystem::path& file);

private:
  s::filesystem::path mPath;
  s::string           mContent;
  SourceMap           mMap;
};

} // namespace f77i

#endif // F77INTERPRET_LEXER_SOURCE_FILE_H
