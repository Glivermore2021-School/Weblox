// Core imports implemented directly in C.  Every function name and signature
// comes from the generated WC.h; gen_stubs.py skips the names in
// tools/implemented.txt so there is exactly one definition of each.

#include "host.h"
#include "abort_debug.h"
#include "guest.h"
#include "deferred.h"

#ifdef WEBLOX_IMPORT_TRACE
// Single definition of the ring buffer; every other translation unit only
// calls the header's macro.
#include "abort_debug.c"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* SDL_GetTicksNS is the portability layer for the monotonic clock. */
#include <SDL3/SDL.h>

void w2c_env_emscripten_console_log(struct w2c_env* env, u32 ptr) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_emscripten_console_log", (u64)(uintptr_t)env, (u64)ptr);
  (void)env;
  fprintf(stderr, "[log ] %s\n", guest_str(ptr));
}

void w2c_env_emscripten_console_warn(struct w2c_env* env, u32 ptr) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_emscripten_console_warn", (u64)(uintptr_t)env, (u64)ptr);
  (void)env;
  fprintf(stderr, "[warn] %s\n", guest_str(ptr));
}

void w2c_env_emscripten_console_error(struct w2c_env* env, u32 ptr) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_emscripten_console_error", (u64)(uintptr_t)env, (u64)ptr);
  (void)env;
  fprintf(stderr, "[err ] %s\n", guest_str(ptr));
}

f64 w2c_env_emscripten_get_now(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_emscripten_get_now", (u64)(uintptr_t)env);
  (void)env;
  // Workers spin in C++ condition-variable waits and only reach a safe point
  // through frequently called imports.  The Rust oracle pumps the worker's
  // mailbox here so completions posted by other threads can run.
  weblox_worker_pump_mailbox();
  // WebClient.js: `var tr=()=>performance.timeOrigin+performance.now()`.
  // That is an absolute epoch timestamp in milliseconds, not elapsed time:
  // timeOrigin is the page's navigation wall-clock time.  Returning elapsed
  // time here made every consumer that compares this to Date.now() or to a
  // guest wall clock see a value ~1.7e12 ms too small.
  static Uint64 start_ns;
  static f64 origin_ms;
  const Uint64 now_ns = SDL_GetTicksNS();
  if (!start_ns) {
    start_ns = now_ns;
    struct timespec ts = {0, 0};
    timespec_get(&ts, TIME_UTC);
    origin_ms = (f64)ts.tv_sec * 1000.0 + (f64)ts.tv_nsec / 1000000.0;
  }
  return origin_ms + (f64)(now_ns - start_ns) / 1000000.0;
}

f64 w2c_env_emscripten_date_now(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_emscripten_date_now", (u64)(uintptr_t)env);
  (void)env;
  return (f64)time(NULL) * 1000.0;
}

u32 w2c_wasi__snapshot__preview1_random_get(
    struct w2c_wasi__snapshot__preview1* env, u32 ptr, u32 len) {
  WEBLOX_IMPORT_TRACE_CALL(
      "w2c_wasi__snapshot__preview1_random_get", (u64)(uintptr_t)env, (u64)ptr, (u64)len);
  (void)env;
  unsigned char* base = (unsigned char*)weblox_mem_base();
  if (!base || (u64)ptr + len > weblox_mem_size()) return 1;
  for (u32 i = 0; i < len; ++i) base[ptr + i] = (unsigned char)rand();
  return 0;
}

u32 w2c_wasi__snapshot__preview1_environ_sizes_get(
    struct w2c_wasi__snapshot__preview1* env, u32 count_ptr, u32 size_ptr) {
  WEBLOX_IMPORT_TRACE_CALL(
      "w2c_wasi__snapshot__preview1_environ_sizes_get", (u64)(uintptr_t)env, (u64)count_ptr, (u64)size_ptr);
  (void)env;
  guest_put_u32(count_ptr, 0);
  guest_put_u32(size_ptr, 0);
  return 0;
}

u32 w2c_wasi__snapshot__preview1_environ_get(
    struct w2c_wasi__snapshot__preview1* env, u32 environ_ptr, u32 buf_ptr) {
  WEBLOX_IMPORT_TRACE_CALL(
      "w2c_wasi__snapshot__preview1_environ_get", (u64)(uintptr_t)env, (u64)environ_ptr, (u64)buf_ptr);
  (void)env; (void)environ_ptr; (void)buf_ptr;
  return 0;
}

u32 w2c_wasi__snapshot__preview1_clock_time_get(
    struct w2c_wasi__snapshot__preview1* env, u32 clock_id, u64 precision,
    u32 out_ptr) {
  WEBLOX_IMPORT_TRACE_CALL(
      "w2c_wasi__snapshot__preview1_clock_time_get", (u64)(uintptr_t)env, (u64)clock_id, (u64)precision, (u64)out_ptr);
  (void)env; (void)precision;
  u64 ns;
  if (clock_id == 0) {
    // WASI realtime == Date.now(): wall clock since the Unix epoch.
    // timespec_get is C11 and present in MSVC; clock_gettime is not.
    struct timespec ts = {0, 0};
    timespec_get(&ts, TIME_UTC);
    ns = (u64)ts.tv_sec * 1000000000ull + (u64)ts.tv_nsec;
  } else if (clock_id == 1 || clock_id == 2 || clock_id == 3) {
    // WebClient.js: clocks 1..3 all use `performance.timeOrigin +
    // performance.now()`, i.e. epoch milliseconds, then round to ns.  An
    // absolute CLOCK_MONOTONIC value (time since boot) is a different epoch;
    // it produced absurd dates (1899/9999) in the engine's log formatting.
    const f64 perf_ms = w2c_env_emscripten_get_now((struct w2c_env*)env);
    const double ns_d = perf_ms * 1000000.0;
    ns = ns_d > 0 ? (u64)ns_d : 0;
  } else {
    ns = 0;
  }
  guest_put_u64(out_ptr, ns);
  return 0;
}

void w2c_wasi__snapshot__preview1_proc_exit(
    struct w2c_wasi__snapshot__preview1* env, u32 code) {
  WEBLOX_IMPORT_TRACE_CALL(
      "w2c_wasi__snapshot__preview1_proc_exit", (u64)(uintptr_t)env, (u64)code);
  (void)env;
  fprintf(stderr, "[exit] guest proc_exit code=%d\n", (int)code);
  exit((int)code);
}
