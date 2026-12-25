#ifndef F77INTERPRET_INTERP_FORMAT_EDITOR_H
#define F77INTERPRET_INTERP_FORMAT_EDITOR_H

#include <span>
#include <string>
#include <string_view>

#include <alias.h>
#include <format.h>
#include <format_code.h>
#include <io_error.h>

namespace f77i {

// Editing under a format, for input and output (ADR-051): Editor is an
// InputEditor or OutputEditor. After each item everything up to the next data
// descriptor is done at once, as libgfortran does.
template <typename Editor>
struct FormatEditor : Editor {
protected:
  // Does what stands before the first data descriptor.
  void start_format(const FormatCode& code) {
    mCode = &code;
    mNext = nullptr;
    mReverts = mReverted = false;
    if (not code.error.empty())
      return this->fail(IoError::FORMAT, code.error);
    mWalker.start(code);
    advance(false);
  }

  // The data descriptor for the next item; nullptr after an error.
  const FormatItem* next_descriptor() {
    if (this->failed()) return nullptr;
    if (mNext == nullptr or mReverted) advance(true);
    return this->failed() ? nullptr : mNext;
  }
  // the item has used the descriptor
  void use_descriptor() { mNext = nullptr; }

  // Does what stands before the next data descriptor. It stays there, or at
  // a ':', without an item.
  void advance(bool item) {
    if (mReverted and item) {
      mReverted = false;
      next_record();
      if (this->failed() or mNext != nullptr) return;
    }
    while (not this->failed()) {
      const FormatItem* next = mWalker.next();
      if (next == nullptr) {
        if (not mReverts) {
          if (item)
            this->fail(IoError::FORMAT, "the format has no edit descriptor "
                       "for an item of the " + s::string(Editor::LIST));
          // gfortran begins again with the first item
          mWalker.start(*mCode);
          return;
        }
        mWalker.revert();
        mReverts = false;
        mReverted = true;
        if (not item) return;
        mReverted = false;
        next_record();
        continue;
      }
      if (is_data(next->kind)) {
        mReverts = true;
        mNext = next;
        return;
      }
      if (next->kind == FD::COLON) {
        if (not item) return;
        continue;
      }
      control(*next);
    }
  }

  // an item that edits none of the list
  virtual void control(const FormatItem& item) = 0;
  virtual void next_record() = 0;

  void wrong_item(const FormatItem& item, s::string_view type) {
    this->fail(IoError::FORMAT, "the edit descriptor " +
               format_items_text({}, {&item, 1}) + " does not take " +
               s::string(type) + " item");
  }

  const FormatCode* mCode = nullptr;

private:
  FormatWalker mWalker;
  const FormatItem* mNext = nullptr;    // the data descriptor that waits for
                                        // an item
  bool mReverts = false;        // reversion is possible: a data descriptor
                                // was used since the last time
  bool mReverted = false;       // a record ends before the next item
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_FORMAT_EDITOR_H
