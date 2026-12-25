#ifndef F77INTERPRET_TEST_TEMP_DIRECTORY_H
#define F77INTERPRET_TEST_TEMP_DIRECTORY_H

#include <stdlib.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include <gtest/gtest.h>

namespace f77i::interp_test {

// A new directory that is the current one, so that a program's files end up
// in it, until this goes away with all that is in it.
struct TempDirectory {
  TempDirectory() : mBefore(std::filesystem::current_path()) {
    std::string path =
        (std::filesystem::temp_directory_path() / "f77iXXXXXX").string();
    if (::mkdtemp(path.data()) == nullptr)
      throw std::filesystem::filesystem_error(
          "mkdtemp", path, std::error_code(errno, std::generic_category()));
    mPath = path;
    std::filesystem::current_path(mPath);
  }
  TempDirectory(const TempDirectory&) = delete;
  TempDirectory& operator=(const TempDirectory&) = delete;
  ~TempDirectory() {
    std::error_code ignored;
    std::filesystem::current_path(mBefore, ignored);
    std::filesystem::remove_all(mPath, ignored);
  }

  const std::filesystem::path& path() const { return mPath; }

private:
  std::filesystem::path mBefore;
  std::filesystem::path mPath;
};

// a test of programs that use files
struct FileTest : testing::Test {
  static std::string content(const std::string& name) {
    std::ifstream in(name, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return in.is_open() ? text.str() : "no file " + name;
  }
  static void create(const std::string& name, const std::string& text) {
    std::ofstream(name, std::ios::binary) << text;
  }

  TempDirectory directory;
};

} // namespace f77i::interp_test

#endif // F77INTERPRET_TEST_TEMP_DIRECTORY_H
