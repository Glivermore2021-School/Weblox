// Assorted Emscripten/RBX imports that are not part of the GPU, text-input or
// WebSocket layers.  Each one mirrors the pinned WebClient.js implementation;
// where the browser has no native analogue the closest cross-platform action
// is taken and the limitation is stated in the comment.
#include "host.h"
#include "guest.h"
#include "abort_debug.h"
#include "fibers.h"
#include "webgpu.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(WEBLOX_HAVE_SDL3)
#include <SDL3/SDL.h>
#endif

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

static void put_i32(u32 addr, int value) { guest_put_u32(addr, (u32)value); }

u32 w2c_env_HaveOffsetConverter(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_HaveOffsetConverter", (u64)(uintptr_t)env);
  (void)env;
  return 0;
}

void w2c_env_RBX_restoreWasmStackTraceLimit(struct w2c_env* env, f64 limit) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_RBX_restoreWasmStackTraceLimit",
                           (u64)(uintptr_t)env, (u64)limit);
  (void)env;
  (void)limit;
}

f64 w2c_env_RBX_setFullWasmStackTrace(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_RBX_setFullWasmStackTrace",
                           (u64)(uintptr_t)env);
  (void)env;
  return 0.0;
}

void w2c_env_0x5F_assert_fail(struct w2c_env* env, u32 assertion, u32 file,
                             u32 line, u32 function) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_0x5F_assert_fail", (u64)(uintptr_t)env,
                           (u64)assertion, (u64)file, (u64)line,
                           (u64)function);
  (void)env;
  fprintf(stderr, "[assert] %s at %s:%u in %s\n", guest_str(assertion),
          guest_str(file), (unsigned)line, guest_str(function));
  abort();
}

void w2c_env_0x5F_call_sighandler(struct w2c_env* env, u32 handler, u32 sig) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_0x5F_call_sighandler", (u64)(uintptr_t)env,
                           (u64)handler, (u64)sig);
  (void)env;
  (void)handler;
  (void)sig;
}

void w2c_env_0x5Fabort_js(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_0x5Fabort_js", (u64)(uintptr_t)env);
  (void)env;
  abort();
}

void w2c_env_0x5Femscripten_log_formatted(struct w2c_env* env, u32 format,
                                          u32 args) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_0x5Femscripten_log_formatted",
                           (u64)(uintptr_t)env, (u64)format, (u64)args);
  (void)env;
  (void)args;
  fprintf(stderr, "[log ] %s\n", guest_str(format));
}

f64 w2c_env_0x5Femscripten_receive_on_main_thread_js(
    struct w2c_env* env, u32 index, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5,
    u32 a6) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_0x5Femscripten_receive_on_main_thread_js",
                           (u64)(uintptr_t)env, (u64)index, (u64)a1, (u64)a2,
                           (u64)a3, (u64)a4, (u64)a5, (u64)a6);
  // The measured runs never call this: a 400-turn and an 800-turn run both
  // log no `[main]` line, and the engine's main-thread tasks arrive through
  // `emscripten_check_mailbox` instead.  Keep the type-correct signature so
  // a caller that does post one sees a no-op rather than a jump through a
  // stale funcref.
  (void)env;
  (void)index;
  (void)a1;
  (void)a2;
  (void)a3;
  (void)a4;
  (void)a5;
  (void)a6;
  return 0.0;
}

void w2c_env_0x5Femscripten_runtime_keepalive_clear(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_0x5Femscripten_runtime_keepalive_clear",
                           (u64)(uintptr_t)env);
  (void)env;
}

void w2c_env_0x5Femscripten_thread_set_strongref(struct w2c_env* env,
                                                 u32 thread) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_0x5Femscripten_thread_set_strongref",
                           (u64)(uintptr_t)env, (u64)thread);
  (void)env;
  (void)thread;
}

u32 w2c_env_0x5Fmsync_js(struct w2c_env* env, u32 addr, u32 len, u32 flags,
                         u32 fd, u32 a5, u64 offset) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_0x5Fmsync_js", (u64)(uintptr_t)env,
                           (u64)addr, (u64)len, (u64)flags, (u64)fd, (u64)a5,
                           offset);
  (void)env;
  (void)addr;
  (void)len;
  (void)flags;
  (void)fd;
  (void)a5;
  (void)offset;
  return 0;
}

void w2c_env_applyPendingBrowserCanvasResize(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_applyPendingBrowserCanvasResize",
                           (u64)(uintptr_t)env);
  (void)env;
  /* The SDL pump applies WINDOW_RESIZED immediately, so there is nothing
   * deferred to apply here. */
}

void w2c_env_emscripten_check_blocking_allowed(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_emscripten_check_blocking_allowed",
                           (u64)(uintptr_t)env);
  (void)env;
}

void w2c_env_emscripten_errn(struct w2c_env* env, u32 ptr, u32 len) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_emscripten_errn", (u64)(uintptr_t)env,
                           (u64)ptr, (u64)len);
  (void)env;
  const char* p = (const char*)guest_ptr(ptr, len);
  if (p) fwrite(p, 1, len, stderr);
}

void w2c_env_emscripten_outn(struct w2c_env* env, u32 ptr, u32 len) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_emscripten_outn", (u64)(uintptr_t)env,
                           (u64)ptr, (u64)len);
  (void)env;
  const char* p = (const char*)guest_ptr(ptr, len);
  if (p) fwrite(p, 1, len, stdout);
}

u32 w2c_env_emscripten_pc_get_function(struct w2c_env* env, u32 pc) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_emscripten_pc_get_function",
                           (u64)(uintptr_t)env, (u64)pc);
  (void)env;
  (void)pc;
  return 0;
}

void w2c_env_emscripten_runtime_keepalive_push(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_emscripten_runtime_keepalive_push",
                           (u64)(uintptr_t)env);
  (void)env;
  /* A joined client's HTTP worker calls this once, immediately before its
   * `emscripten_start_fetch` burst, so it marks the start of the engine's
   * fetch path (measured 2026-12-04 in the worker realm: 117 ms). */
  fprintf(stderr, "[keep] keepalive_push main=%d\n",
          weblox_fiber_on_main_thread());
}

u32 w2c_env_emscripten_stack_snapshot(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_emscripten_stack_snapshot",
                           (u64)(uintptr_t)env);
  (void)env;
  return 0;
}

u32 w2c_env_emscripten_stack_unwind_buffer(struct w2c_env* env, u32 buffer,
                                           u32 count, u32 pc) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_emscripten_stack_unwind_buffer",
                           (u64)(uintptr_t)env, (u64)buffer, (u64)count,
                           (u64)pc);
  (void)env;
  (void)buffer;
  (void)count;
  (void)pc;
  return 0;
}

u32 w2c_env_emscripten_webgpu_get_device(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_emscripten_webgpu_get_device",
                           (u64)(uintptr_t)env);
  (void)env;
  /* The guest sees a JS object handle.  Return the handle for the device the
   * host created; 0 means the browser would have rejected `navigator.gpu`. */
  u32 handle = webgpu_device_handle();
  fprintf(stderr, "[gpu] emscripten_webgpu_get_device -> %u\n", handle);
  return handle;
}

void w2c_env_exit(struct w2c_env* env, u32 code) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_exit", (u64)(uintptr_t)env, (u64)code);
  (void)env;
  exit((int)code);
}

void w2c_env_js_external_content_sharing_deliver(struct w2c_env* env, u32 text,
                                                 u32 share) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_js_external_content_sharing_deliver",
                           (u64)(uintptr_t)env, (u64)text, (u64)share);
  (void)env;
  (void)share;
#if defined(WEBLOX_HAVE_SDL3)
  SDL_SetClipboardText(guest_str(text));
#else
  (void)text;
#endif
}

u32 w2c_env_js_linking_open_url(struct w2c_env* env, u32 url_ptr, u32 request) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_js_linking_open_url", (u64)(uintptr_t)env,
                           (u64)url_ptr, (u64)request);
  (void)env;
  (void)request;
  const char* url = guest_str(url_ptr);
  if (strncmp(url, "https://", 8) != 0 && strncmp(url, "http://", 7) != 0)
    return 0;
#if defined(WEBLOX_HAVE_SDL3)
  return SDL_OpenURL(url) == 0 ? 1u : 0u;
#else
  return 0;
#endif
}

f64 w2c_env_js_web_client_ms_since_navigation(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_js_web_client_ms_since_navigation",
                           (u64)(uintptr_t)env);
  (void)env;
  static uint64_t start_ns;
  uint64_t now;
#if defined(WEBLOX_HAVE_SDL3)
  now = SDL_GetTicksNS();
#else
  now = (uint64_t)clock() * (1000000000ull / CLOCKS_PER_SEC);
#endif
  if (!start_ns) start_ns = now;
  return (f64)(now - start_ns) / 1000000.0;
}

u32 w2c_env_js_web_client_wasm_cache_state(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_js_web_client_wasm_cache_state",
                           (u64)(uintptr_t)env);
  (void)env;
  return 0;
}

void w2c_env_presentBrowserFrame(struct w2c_env* env, u32 encoder, u32 texture,
                                 u32 command_buffer) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_presentBrowserFrame", (u64)(uintptr_t)env,
                           (u64)encoder, (u64)texture, (u64)command_buffer);
  (void)env;
  /* The first argument is the WGPUDevice handle (the browser glue calls
   * device.createCommandEncoder()); the name is inherited from the loader. */
  webgpu_present(encoder, texture, command_buffer);
}

u32 w2c_env_getWebGpuTimestampInterval(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_getWebGpuTimestampInterval",
                           (u64)(uintptr_t)env);
  (void)env;
  /* WebClient.js reads ?webgpuTimestampInterval= from the page URL, clamps it
   * to 1..120 and defaults to 4.  The native host has no page URL. */
  return 4;
}

u32 w2c_wasi__snapshot__preview1_fd_pread(struct w2c_wasi__snapshot__preview1* env, u32 fd,
                     u32 iovs, u32 iovs_len, u64 offset, u32 nread_ptr) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_fd_pread", (u64)(uintptr_t)env, (u64)fd,
                           (u64)iovs, (u64)iovs_len, offset, (u64)nread_ptr);
  (void)env;
  if (!iovs_len) {
    guest_put_u32(nread_ptr, 0);
    return 0;
  }
  u64 total = 0;
  for (u32 i = 0; i < iovs_len; ++i) {
    u32 buf = 0, len = 0;
    const unsigned char* iv = guest_ptr(iovs + i * 8, 8);
    if (!iv) return 8; /* EBADF: bad iovec */
    memcpy(&buf, iv, 4);
    memcpy(&len, iv + 4, 4);
    if (!len) continue;
    unsigned char* dst = guest_ptr(buf, len);
    if (!dst) return 8;
    int got;
#ifdef _WIN32
    if (_lseeki64((int)fd, (__int64)(offset + total), SEEK_SET) < 0) return 29;
    got = _read((int)fd, dst, (unsigned)len);
#else
    got = (int)pread((int)fd, dst, len, (off_t)(offset + total));
#endif
    if (got < 0) return 29; /* EIO */
    total += (u64)got;
    if ((u32)got < len) break;
  }
  guest_put_u32(nread_ptr, (u32)total);
  return 0;
}
