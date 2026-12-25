#ifndef F77INTERPRET_INTERP_CALENDAR_H
#define F77INTERPRET_INTERP_CALENDAR_H

#include <cstdint>

#include <string_view>

#include <alias.h>
#include <native_env.h>

namespace f77i {

// The intrinsics for the date and the time of day (ADR-058); a time is in
// seconds since 1970.

// CTIME and FDATE: "Thu Jan  1 00:00:00 1970" in local time, empty for a
// year that is out of range. The subroutines leave a variable that is too
// short for it blank.
s::string_view time_text(NativeEnv& env, s::int64_t time);
s::string_view date_text(NativeEnv& env);
void store_time_text(NativeEnv& env, s::int64_t time, Target result);
void store_date_text(NativeEnv& env, Target date);
// GMTIME and LTIME: the nine numbers of C's struct tm
void store_utc(NativeEnv& env, s::int64_t time, Target values);
void store_local(NativeEnv& env, s::int64_t time, Target values);
// IDATE: day, month and year; ITIME: hour, minute and second
void store_date(NativeEnv& env, Target values);
void store_time(NativeEnv& env, Target values);
void store_date_and_time(
    NativeEnv& env,
    Target date,
    Target time,
    Target zone,
    Target values);
// SECNDS: seconds since midnight, less those of since
float seconds_since(NativeEnv& env, float since);

} // namespace f77i

#endif // F77INTERPRET_INTERP_CALENDAR_H
