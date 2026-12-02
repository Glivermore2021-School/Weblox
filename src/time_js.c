// time.h imports: the engine's musl calls these instead of the host libc.
//
// Behaviour matches the pinned WebClient.js:
//   _gmtime_js   writes 8 tm fields (sec..yday) and returns 0, or 1 for an
//                unrepresentable time.
//   _localtime_js writes those 8 plus isdst and gmtoff (offset 36).
//   _mktime_js   reads 9 fields, normalises them with mktime(), writes the
//                normalised fields back and returns seconds.
//   _tzset_js    writes the standard offset in seconds west of UTC, the
//                daylight flag, and two "UTC+HHMM" names in the caller's
//                buffer.
//
// All four are plain C11 plus small _WIN32 shims; no POSIX-only call is used
// on Windows.
#include "host.h"
#include "guest.h"
#include "abort_debug.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WEBLOX_TZSET _tzset
#define WEBLOX_TZ_STD _timezone
#define WEBLOX_TZ_DST _daylight
static int web_utc_tm(time_t t, struct tm* out) { return gmtime_s(out, &t) == 0; }
static int web_local_tm(time_t t, struct tm* out) { return localtime_s(out, &t) == 0; }
#else
#define WEBLOX_TZSET tzset
#define WEBLOX_TZ_STD timezone
#define WEBLOX_TZ_DST daylight
static int web_utc_tm(time_t t, struct tm* out) { return gmtime_r(&t, out) != NULL; }
static int web_local_tm(time_t t, struct tm* out) { return localtime_r(&t, out) != NULL; }
#endif

static u32 get_i32(u32 addr) {
  u32 v = 0;
  const unsigned char* p = guest_ptr(addr, 4);
  if (p) memcpy(&v, p, 4);
  return v;
}

static void put_i32(u32 addr, int value) {
  guest_put_u32(addr, (u32)value);
}

static void write_tm8(u32 addr, const struct tm* tm) {
  put_i32(addr + 0, tm->tm_sec);
  put_i32(addr + 4, tm->tm_min);
  put_i32(addr + 8, tm->tm_hour);
  put_i32(addr + 12, tm->tm_mday);
  put_i32(addr + 16, tm->tm_mon);
  put_i32(addr + 20, tm->tm_year);
  put_i32(addr + 24, tm->tm_wday);
  put_i32(addr + 28, tm->tm_yday);
}

static void write_tm9(u32 addr, const struct tm* tm) {
  write_tm8(addr, tm);
  put_i32(addr + 32, tm->tm_isdst);
}

u32 w2c_env_0x5Fgmtime_js(struct w2c_env* env, u64 time_s, u32 tm_ptr) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_0x5Fgmtime_js", (u64)(uintptr_t)env,
                           time_s, (u64)tm_ptr);
  (void)env;
  struct tm tm;
  if (!web_utc_tm((time_t)time_s, &tm)) return 1;
  write_tm8(tm_ptr, &tm);
  return 0;
}

u32 w2c_env_0x5Flocaltime_js(struct w2c_env* env, u64 time_s, u32 tm_ptr) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_0x5Flocaltime_js", (u64)(uintptr_t)env,
                           time_s, (u64)tm_ptr);
  (void)env;
  time_t t = (time_t)time_s;
  struct tm tm;
  if (!web_local_tm(t, &tm)) return 1;
  write_tm9(tm_ptr, &tm);
#if defined(__GLIBC__) || defined(__APPLE__) || defined(__FreeBSD__) || \
    defined(__linux__)
  put_i32(tm_ptr + 36, (int)tm.tm_gmtoff);
#else
  /* No tm_gmtoff on Windows: derive it from the local/UTC difference. */
  struct tm copy = tm;
  time_t as_utc = _mkgmtime64(&copy);
  time_t as_local = mktime(&tm);
  put_i32(tm_ptr + 36, (int)difftime(as_local, as_utc));
#endif
  return 0;
}

u64 w2c_env_0x5Fmktime_js(struct w2c_env* env, u32 tm_ptr) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_0x5Fmktime_js", (u64)(uintptr_t)env,
                           (u64)tm_ptr);
  (void)env;
  struct tm tm;
  memset(&tm, 0, sizeof tm);
  tm.tm_sec = (int)get_i32(tm_ptr + 0);
  tm.tm_min = (int)get_i32(tm_ptr + 4);
  tm.tm_hour = (int)get_i32(tm_ptr + 8);
  tm.tm_mday = (int)get_i32(tm_ptr + 12);
  tm.tm_mon = (int)get_i32(tm_ptr + 16);
  tm.tm_year = (int)get_i32(tm_ptr + 20);
  tm.tm_wday = (int)get_i32(tm_ptr + 24);
  tm.tm_yday = (int)get_i32(tm_ptr + 28);
  tm.tm_isdst = (int)get_i32(tm_ptr + 32);
  time_t t = mktime(&tm);
  if (t == (time_t)-1) return (u64)-1;
  write_tm9(tm_ptr, &tm);
  return (u64)t;
}

// Minutes west of UTC at `t` (the sign JS getTimezoneOffset() returns).
static long offset_minutes(time_t t) {
#if defined(__GLIBC__) || defined(__APPLE__) || defined(__FreeBSD__) || \
    defined(__linux__)
  struct tm tm;
  if (!web_local_tm(t, &tm)) return 0;
  return (long)(-tm.tm_gmtoff / 60);
#else
  struct tm tm;
  if (!web_local_tm(t, &tm)) return 0;
  struct tm copy = tm;
  time_t as_utc = _mkgmtime64(&copy);
  time_t as_local = mktime(&tm);
  return (long)(difftime(as_local, as_utc) / 60);
#endif
}

static void format_utc_name(char out[17], long minutes_west) {
  long a = minutes_west < 0 ? -minutes_west : minutes_west;
  char sign = minutes_west > 0 ? '-' : '+';
  snprintf(out, 17, "UTC%c%02ld%02ld", sign, a / 60, a % 60);
}

void w2c_env_0x5Ftzset_js(struct w2c_env* env, u32 timezone_ptr,
                          u32 daylight_ptr, u32 tzname_ptr, u32 tzname_buf) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_0x5Ftzset_js", (u64)(uintptr_t)env,
                           (u64)timezone_ptr, (u64)daylight_ptr,
                           (u64)tzname_ptr, (u64)tzname_buf);
  (void)env;
  WEBLOX_TZSET();
  guest_put_u32(timezone_ptr, (u32)WEBLOX_TZ_STD);
  guest_put_u32(daylight_ptr, (u32)(WEBLOX_TZ_DST != 0));
  if (!tzname_ptr || !tzname_buf) return;

  time_t now = time(NULL);
  int year = 1970;
  struct tm lt;
  if (web_local_tm(now, &lt)) year = lt.tm_year + 1900;

  struct tm jan, jul;
  memset(&jan, 0, sizeof jan);
  memset(&jul, 0, sizeof jul);
  jan.tm_year = year - 1900;
  jan.tm_mon = 0;
  jan.tm_mday = 1;
  jan.tm_isdst = -1;
  jul = jan;
  jul.tm_mon = 6;

  long winter = offset_minutes(mktime(&jan));
  long summer = offset_minutes(mktime(&jul));

  char winter_name[17], summer_name[17];
  format_utc_name(winter_name, winter);
  format_utc_name(summer_name, summer);

  const char* first;
  const char* second;
  if (summer < winter) {
    first = winter_name;
    second = summer_name;
  } else {
    first = summer_name;
    second = winter_name;
  }
  size_t first_len = strlen(first) + 1;
  size_t second_len = strlen(second) + 1;
  unsigned char* buf = guest_ptr(tzname_buf, first_len + second_len);
  if (!buf) return;
  memcpy(buf, first, first_len);
  memcpy(buf + 17, second, second_len);
  guest_put_u32(tzname_ptr, tzname_buf);
  guest_put_u32(tzname_ptr + 4, tzname_buf + 17);
}
