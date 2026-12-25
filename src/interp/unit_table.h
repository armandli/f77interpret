#ifndef F77INTERPRET_INTERP_UNIT_TABLE_H
#define F77INTERPRET_INTERP_UNIT_TABLE_H

#include <cstdint>

#include <istream>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>

#include <alias.h>
#include <io_error.h>
#include <io_unit.h>
#include <text_unit.h>

namespace f77i {

// The specifiers of OPEN and CLOSE that are texts; INQUIRE has FILE
enum class SP : s::uint32_t {
  FILE, STATUS, ACCESS, FORM, BLANK, ACTION, POSITION,
};

// Those one statement has, and RECL=.
struct UnitSpecs {
  void set(SP kind, s::string_view text) {
    values[static_cast<s::uint32_t>(kind)] = text;
    given |= 1u << static_cast<s::uint32_t>(kind);
  }
  bool has(SP kind) const {
    return (given >> static_cast<s::uint32_t>(kind) & 1) != 0;
  }
  s::string_view operator[](SP kind) const {
    return values[static_cast<s::uint32_t>(kind)];
  }

  s::string_view values[7];
  s::optional<s::int64_t> recl;
  s::uint32_t given = 0;
};

// The results of INQUIRE: LOGICAL, INTEGER and CHARACTER ones.
enum class AN : s::uint32_t {
  EXIST, OPENED, NAMED, NUMBER, RECL, NEXTREC, NAME, ACCESS, SEQUENTIAL,
  DIRECT, FORM, FORMATTED, UNFORMATTED, BLANK, ACTION, POSITION,
};

// What INQUIRE says of a unit or file; first as for one without a unit.
struct Inquiry {
  // a LOGICAL result is 0 or 1
  s::int64_t number_of(AN kind) const;
  s::string_view text_of(AN kind) const;

  s::string name;
  s::string_view access = "UNDEFINED";
  s::string_view sequential = "UNKNOWN";
  s::string_view direct = "UNKNOWN";
  s::string_view form = "UNDEFINED";
  s::string_view formatted = "UNKNOWN";
  s::string_view unformatted = "UNKNOWN";
  s::string_view blank = "UNDEFINED";
  s::string_view action = "UNDEFINED";
  s::string_view position = "UNDEFINED";
  s::int64_t number = -1;
  s::int64_t recl = -1;
  s::int64_t next_record = 0;
  bool exists = false;
  bool opened = false;
  bool named = false;           // without it name says nothing
};

// What the values of an OPEN's specifiers are (unit_table.cpp).
struct OpenModes;

// The units by number. 0, 5 and 6 are connected when the program starts; the
// others, and these once they are closed, are fort.N in the current directory
// until an OPEN says otherwise.
struct UnitTable {
  // flush_records: out is a terminal
  UnitTable(
      s::istream& in,
      s::ostream& out,
      s::ostream& err,
      bool flush_records,
      bool session = false);

  // The unit, nullptr if it is not connected
  IoUnit* find(s::int64_t number) {
    if (mLast != nullptr and mLastNumber == number) return mLast;
    auto it = mUnits.find(number);
    if (it == mUnits.end()) return nullptr;
    mLastNumber = number;
    return mLast = it->second.get();
  }
  // The unit for a READ or WRITE, connected now if it is not, for formatted
  // records or others; nullptr if that fails, for the reason in status.
  IoUnit* connect(s::int64_t number, bool formatted, IoStatus& status) {
    IoUnit* unit = find(number);
    return unit != nullptr ? unit : connect_new(number, formatted, status);
  }
  IoStatus open(s::int64_t number, const UnitSpecs& specs);
  IoStatus close(s::int64_t number, const UnitSpecs& specs);
  IoStatus rewind(s::int64_t number);
  IoStatus backspace(s::int64_t number);
  IoStatus endfile(s::int64_t number);
  Inquiry inquire(s::int64_t number);
  Inquiry inquire(s::string_view name);
  // Writes what the unit has buffered, all units for a negative number.
  void flush(s::int64_t number);
  // The program ends: writes and closes all units. The first error of this
  // call and those before it.
  const IoStatus& finish();
  // The next character of standard input, whatever unit 5 is now.
  int input_character() { return mInput->get(); }
  // see VM
  bool next_line(s::string& line) { return mInput->next_line(line); }
  int input_lines() { return mInput->lines(); }

private:
  IoUnit* connect_new(s::int64_t number, bool formatted, IoStatus& status);
  // The new unit replaces none.
  IoStatus open_file(
      s::int64_t number,
      const UnitSpecs& specs,
      const OpenModes& modes);
  // an OPEN of the file the unit is connected to
  IoStatus reopen(IoUnit& unit, const OpenModes& modes);
  static void describe(IoUnit& unit, Inquiry& inquiry);
  // Closes and forgets the unit.
  IoStatus disconnect(s::int64_t number);

  umap<s::int64_t, s::shared_ptr<IoUnit>> mUnits;
  s::shared_ptr<TextUnit> mInput;       // standard input, for PAUSE
  IoStatus mFailure;
  IoUnit* mLast = nullptr;            // the last one found
  s::int64_t mLastNumber = 0;
};

} // namespace f77i

#endif // F77INTERPRET_INTERP_UNIT_TABLE_H
