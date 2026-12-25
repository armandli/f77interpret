#include <calendar.h>

#include <time.h>

#include <cmath>
#include <cstdio>
#include <cstring>

#include <string>

namespace f77i {

namespace {

struct Moment {
  s::tm local;
  int milliseconds;
};

Moment now() {
  timespec time{};
  ::clock_gettime(CLOCK_REALTIME, &time);
  Moment moment{};
  ::localtime_r(&time.tv_sec, &moment.local);
  moment.milliseconds = static_cast<int>(time.tv_nsec / 1'000'000);
  return moment;
}

s::string text_of(s::int64_t time) {
  auto seconds = static_cast<time_t>(time);
  s::tm parts{};
  if (::localtime_r(&seconds, &parts) == nullptr) return {};
  char text[64];
  return {text, ::strftime(text, sizeof text, "%a %b %e %H:%M:%S %Y",
                            &parts)};
}

s::string_view kept_text(NativeEnv& env, const s::string& text) {
  char* to = env.native_text(text.size());
  s::memcpy(to, text.data(), text.size());
  return {to, text.size()};
}

void store_parts(s::int64_t time, bool local, const Target& values) {
  auto seconds = static_cast<time_t>(time);
  s::tm t{};
  if (local) ::localtime_r(&seconds, &t);
  else ::gmtime_r(&seconds, &t);
  const s::int64_t parts[] = {t.tm_sec, t.tm_min, t.tm_hour, t.tm_mday,
                              t.tm_mon, t.tm_year, t.tm_wday, t.tm_yday,
                              t.tm_isdst};
  values.set_integers(parts);
}

template <typename... Args>
s::string formatted(const char* format, Args... args) {
  char text[64];
  int size = s::snprintf(text, sizeof text, format, args...);
  return {text, static_cast<s::size_t>(size)};
}

} // namespace

s::string_view time_text(NativeEnv& env, s::int64_t time) {
  return kept_text(env, text_of(time));
}

s::string_view date_text(NativeEnv& env) {
  return time_text(env, ::time(nullptr));
}

void store_time_text(NativeEnv&, s::int64_t time, Target result) {
  s::string text = text_of(time);
  bool fits = static_cast<s::int64_t>(text.size()) <= result.size;
  result.set_text(fits ? text : "");
}

void store_date_text(NativeEnv& env, Target date) {
  store_time_text(env, ::time(nullptr), date);
}

void store_utc(NativeEnv&, s::int64_t time, Target values) {
  store_parts(time, false, values);
}

void store_local(NativeEnv&, s::int64_t time, Target values) {
  store_parts(time, true, values);
}

void store_date(NativeEnv&, Target values) {
  s::tm t = now().local;
  const s::int64_t parts[] = {t.tm_mday, t.tm_mon + 1, t.tm_year + 1900};
  values.set_integers(parts);
}

void store_time(NativeEnv&, Target values) {
  s::tm t = now().local;
  const s::int64_t parts[] = {t.tm_hour, t.tm_min, t.tm_sec};
  values.set_integers(parts);
}

void store_date_and_time(
    NativeEnv&,
    Target date,
    Target time,
    Target zone,
    Target values)
{
  auto [t, ms] = now();
  int year = t.tm_year + 1900;
  int month = t.tm_mon + 1;
  auto offset = static_cast<int>(t.tm_gmtoff / 60);
  date.set_text(formatted("%04d%02d%02d", year, month, t.tm_mday));
  time.set_text(formatted("%02d%02d%02d.%03d", t.tm_hour, t.tm_min, t.tm_sec,
                          ms));
  zone.set_text(formatted("%c%02d%02d", offset < 0 ? '-' : '+',
                          s::abs(offset) / 60, s::abs(offset) % 60));
  const s::int64_t parts[] = {year, month, t.tm_mday, offset, t.tm_hour,
                              t.tm_min, t.tm_sec, ms};
  values.set_integers(parts);
}

// since is one of the last day if it is later than now; in REAL*4, as in
// libgfortran
float seconds_since(NativeEnv&, float since) {
  static constexpr float DAY = 86400;
  auto [t, ms] = now();
  auto time = static_cast<float>(3600.0 * t.tm_hour + 60.0 * t.tm_min +
                                 t.tm_sec + 0.001 * ms);
  float start = s::fmod(since, DAY);
  if (time < start) start -= DAY;
  return time - start;
}

} // namespace f77i
