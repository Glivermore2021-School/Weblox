// C11 entry point.  The generated engine is plain C, so this host speaks its
// ABI directly: no extern "C" wrappers, no C++ runtime, no compatibility hacks.

#include "host.h"

#include "asm_const.h"
#include "prepare.h"
#include "window.h"
#include "gl.h"
#include "webgpu.h"
#include "webtransport.h"
#ifdef WEBLOX_HAVE_SDL3
#include "fibers.h"
#include "deferred.h"
#endif
#ifdef WEBLOX_USE_HTTP
#include "http.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

// g_mem, g_env and g_wasi are defined by the generated stubs.c.
w2c_WebClient* weblox_instance;

#ifdef WEBLOX_HAVE_SDL3
static void main_turn(void* arg) {
  w2c_WebClient_0x5F_main_argc_argv((w2c_WebClient*)arg, 0, 0);
}
#endif

// Monotonic nanoseconds for the startup/frame benchmark.  wall_ms() is a
// calendar clock, which an NTP step can move; a timing number must not be.
static long long now_ns(void) {
#ifdef _WIN32
  static LARGE_INTEGER frequency;
  static int have_frequency;
  if (!have_frequency) {
    QueryPerformanceFrequency(&frequency);
    have_frequency = 1;
  }
  LARGE_INTEGER counter;
  QueryPerformanceCounter(&counter);
  if (frequency.QuadPart == 0) return 0;
  return (long long)(counter.QuadPart * 1000000000LL / frequency.QuadPart);
#else
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
  return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
#endif
}

static long long wall_ms(void) {
#ifdef _WIN32
  LARGE_INTEGER frequency, counter;
  QueryPerformanceFrequency(&frequency);
  QueryPerformanceCounter(&counter);
  return (long long)(counter.QuadPart * 1000 / frequency.QuadPart);
#else
  struct timespec ts;
  if (timespec_get(&ts, TIME_UTC) != TIME_UTC) return 0;
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
#endif
}

#if defined(_WIN32) && defined(WEBLOX_ENGINE_DLL)
// A shared engine DLL exports these module constants as data addresses, and
// WC.h declares them without __declspec(dllimport), so clang-cl would read the
// import table instead of the DLL's data.  Resolve by name.  Static and source
// builds link the symbols directly and must not take this path: there is no
// DLL to look them up in.
static const void* dll_constant(const char* name) {
  HMODULE module = GetModuleHandleA("engine-windows-x64.dll");
  FARPROC address = module ? GetProcAddress(module, name) : NULL;
  if (!address) {
    fprintf(stderr, "missing DLL constant %s\n", name);
    abort();
  }
  return (const void*)address;
}
#endif

static void allocate_memory(void) {
#if defined(_WIN32) && defined(WEBLOX_ENGINE_DLL)
  const u64 max_pages = *(const u64*)dll_constant("wasm2c_WebClient_max_env_memory");
  const u64 page_size =
      *(const u32*)dll_constant("wasm2c_WebClient_pagesize_env_memory");
  const u8 is64 = *(const u8*)dll_constant("wasm2c_WebClient_is64_env_memory");
#else
  const u64 max_pages = wasm2c_WebClient_max_env_memory;
  const u64 page_size = wasm2c_WebClient_pagesize_env_memory;
  const u8 is64 = wasm2c_WebClient_is64_env_memory;
#endif
#ifdef _WIN32
  // WABT reserves 8 GiB with guard pages on Windows; that fails on runners.
  // Reserve the 4 GiB range directly and commit all of it: data segments live
  // near 2 GiB.
  const u64 reserve_bytes = max_pages * page_size;
  unsigned char* base = (unsigned char*)VirtualAlloc(
      NULL, (SIZE_T)reserve_bytes, MEM_RESERVE, PAGE_NOACCESS);
  if (!base || !VirtualAlloc(base, (SIZE_T)reserve_bytes, MEM_COMMIT,
                             PAGE_READWRITE)) {
    fprintf(stderr, "VirtualAlloc failed for guest memory\n");
    abort();
  }
  g_mem.data = (void*)base;
  g_mem.data_end = base + reserve_bytes;
  g_mem.pages = max_pages;
  g_mem.max_pages = max_pages;
  g_mem.size = reserve_bytes;
  g_mem.page_size = (u32)page_size;
  g_mem.is64 = is64 != 0;
  InitializeCriticalSection(&g_mem.mem_lock);
#else
  // mmap reserves 4 GiB lazily; commit nothing until the guest touches it.
  wasm_rt_allocate_memory_shared(&g_mem, max_pages, max_pages, is64,
                                 (u32)page_size);
#endif
}

static void free_memory(void) {
#ifdef _WIN32
  DeleteCriticalSection(&g_mem.mem_lock);
  VirtualFree((void*)g_mem.data, 0, MEM_RELEASE);
#else
  wasm_rt_free_memory_shared(&g_mem);
#endif
}

int main(void) {
  const long long t_start = now_ns();
  setvbuf(stdout, NULL, _IONBF, 0);
  printf("CPP_BEGIN\n");
  wasm_rt_init();
  printf("RT_INIT\n");
  allocate_memory();
  printf("MEM=%llu\n", (unsigned long long)g_mem.size);
  weblox_asm_const_init();
#ifdef WEBLOX_HAVE_SDL3
  weblox_fibers_init();
#endif
  weblox_window_init(1280, 720);
  gl_init(weblox_window_gl_loader());
  webgpu_init();
  wt_init();
  const long long t_preinit = now_ns();

  w2c_WebClient inst;
  memset(&inst, 0, sizeof inst);
  wasm2c_WebClient_instantiate(&inst, &g_env, &g_wasi);
  weblox_instance = &inst;
  const long long t_instantiate = now_ns();
  printf("SMOKE_OK mem=%llu\n", (unsigned long long)g_mem.size);
  // `instantiate` is the engine-dependent part of startup: it materialises the
  // data segments and the function tables.  Machine-readable so two engine
  // archives can be compared without parsing prose.
  printf("BENCH startup_ms=%lld preinit_ms=%lld instantiate_ms=%lld\n",
         (t_instantiate - t_start) / 1000000,
         (t_preinit - t_start) / 1000000,
         (t_instantiate - t_preinit) / 1000000);

  const char* run_ms = getenv("WEBLOX_RUN_MS");
  if (run_ms && *run_ms && weblox_instance) {
#ifdef WEBLOX_HAVE_SDL3
    // ctors is the one 1.2 M-line run-once function; timing it separately is
    // what tells an opt-level change on that function apart from the run loop.
    const long long t_ctors_begin = now_ns();
    w2c_WebClient_0x5F_wasm_call_ctors(&inst);
    const long long t_ctors = now_ns();
    weblox_thread_maybe_init_main(&inst);
    if (weblox_prepare(&inst) != 0) fprintf(stderr, "prepare failed\n");
    const long long t_prepare = now_ns();
    void* root = weblox_run_on_root(&inst, main_turn, &inst);
    const long long t_root = now_ns();
    int turns = 0;
    long long first_frame_ns = 0;
    const long long t_loop = now_ns();
    long long deadline = wall_ms() + atoi(run_ms);
    while (wall_ms() < deadline) {
      weblox_window_pump();
      weblox_deferred_pump(&inst);
#ifdef WEBLOX_USE_HTTP
      weblox_http_pump(&inst);
#endif
      wt_pump();
      weblox_window_present();
      if (first_frame_ns == 0) first_frame_ns = now_ns() - t_root;
      ++turns;
      if (weblox_window_should_close()) break;
#ifdef WEBLOX_HAVE_SDL3
      // main() usually exits via the engine's "live runtime" wasm exception;
      // the browser keeps calling rAF after that, so do not stop the loop.
      if (root && weblox_root_done(root)) {
        weblox_root_free(root);
        root = NULL;
      }
#endif
    }
    printf("RUN_TURNS=%d\n", turns);
    {
      const long long loop_ns = now_ns() - t_loop;
      printf("BENCH ctors_ms=%lld prepare_ms=%lld first_frame_ms=%lld"
             " loop_ms=%lld frame_us=%lld turns=%d\n",
             (t_ctors - t_ctors_begin) / 1000000,
             (t_prepare - t_ctors) / 1000000,
             first_frame_ns / 1000000,
             loop_ns / 1000000,
             turns > 0 ? loop_ns / (1000 * (long long)turns) : 0,
             turns);
    }
#ifdef WEBLOX_HAVE_SDL3
    if (root) weblox_root_free(root);
#endif
    weblox_window_shutdown();
#else
    fprintf(stderr, "WEBLOX_RUN_MS needs SDL3/fiber support\n");
#endif
  }

#ifdef WEBLOX_IMPORT_TRACE
  extern void weblox_import_trace_dump(void);
  weblox_import_trace_dump();
#endif
  fprintf(stderr, "[exit] freeing instance\n");
  wasm2c_WebClient_free(&inst);
  fprintf(stderr, "[exit] freeing memory\n");
  free_memory();
  fprintf(stderr, "[exit] done\n");
  // Worker threads and SDL's atexit handlers can keep the process alive after
  // the host is finished; bounded runs must always terminate.
  _Exit(0);
  abort();  // unreachable, keeps compilers honest
}
