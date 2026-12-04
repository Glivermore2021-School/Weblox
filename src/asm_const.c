// Emscripten EM_ASM dispatch, ported from v3-wasm2c/glue.c and the proven C++
// host (cpp/asm_const.cpp).  The keys are page-side closure IDs, not wasm
// indices; we implement the ones with an observable effect on client control
// flow (join/exit/crash hooks, timing, RNG, audio sample rate) and log the rest
// once each.  All guest reads go through guest.h - no hardcoded addresses.

/* clock_gettime() is POSIX, not ISO C; ask for it before any system header. */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "asm_const.h"
#include "guest.h"
#include "abort_debug.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* SDL3 is a required dependency and already provides the portability layer:
   SDL_GetTicksNS is monotonic on every platform, so no clock_gettime /
   QueryPerformanceCounter pair is needed here. */
#include <SDL3/SDL.h>



enum { A_I32 = 'i', A_F32 = 'f', A_F64 = 'd', A_I64 = 'j', A_PTR = 'p' };

typedef struct {
  char kind;
  union {
    u32 i;
    u64 j;
    double d;
    u32 p;
  } v;
} Arg;

#define ARG_MAX 8

/* ---------------------------------------------------------------- clock -- */

static int g_clock_ready;
static Uint64 g_start_ns;

void weblox_asm_const_init(void) {
  if (g_clock_ready) return;
  g_clock_ready = 1;
  g_start_ns = SDL_GetTicksNS();
}

/* performance.now(): milliseconds since process start, monotonic. */
static double now_ms(void) {
  if (!g_clock_ready) weblox_asm_const_init();
  return (double)(SDL_GetTicksNS() - g_start_ns) / 1000000.0;
}

/* getRandomValue: OS entropy where available, C11 rand() as fallback. */
static u32 random_u32(void) {
  /* SDL_rand_bits is seeded from the OS on first use on every platform. */
  return (u32)SDL_rand_bits();
}

/* --------------------------------------------------------------- decoding -- */

/* The signature is a C string in guest memory.  As in yt() in the JS glue,
 * integers and pointers advance 4 bytes; i64/f64 advance 8 and keep the
 * cursor 8-byte aligned. */
static int decode(u32 sigp, u32 buf, Arg* out) {
  const char* sig = guest_str(sigp);
  int n = 0;
  u32 off = 0;
  for (const char* c = sig; *c && n < ARG_MAX; ++c) {
    int wide = (*c == A_I64 || *c == A_F64);
    if (wide && (off & 7)) off += 4;
    Arg a;
    memset(&a, 0, sizeof a);
    a.kind = *c;
    u64 addr = (u64)buf + off;
    const unsigned char* p =
        addr <= UINT32_MAX ? guest_ptr((u32)addr, wide ? 8 : 4) : NULL;
    if (p) {
      switch (*c) {
        case A_I32: memcpy(&a.v.i, p, 4); break;
        case A_F32: {
          float f;
          memcpy(&f, p, sizeof f);
          a.v.d = (double)f;
          break;
        }
        case A_F64: memcpy(&a.v.d, p, 8); break;
        case A_I64: memcpy(&a.v.j, p, 8); break;
        default:    memcpy(&a.v.p, p, 4); break;
      }
    }
    out[n++] = a;
    off += wide ? 8 : 4;
  }
  return n;
}

static double arg_number(const Arg* a) {
  switch (a->kind) {
    case A_F32:
    case A_F64: return a->v.d;
    case A_I64: return (double)a->v.j;
    default:    return (double)(s32)a->v.i;
  }
}

static int arg_int(const Arg* a) { return (int)(s32)a->v.i; }

static const char* arg_string(const Arg* a) { return guest_str(a->v.p); }

static void emit(const char* name, const Arg* a, int n) {
  fprintf(stderr, "[asm] %s(", name);
  for (int i = 0; i < n; ++i) {
    if (a[i].kind == A_PTR) {
      fprintf(stderr, "\"%s\"", arg_string(&a[i]));
    } else if (a[i].kind == A_I64 || a[i].kind == A_F64 ||
               a[i].kind == A_F32) {
      fprintf(stderr, "%.17g", arg_number(&a[i]));
    } else {
      fprintf(stderr, "%d", arg_int(&a[i]));
    }
    if (i + 1 < n) fprintf(stderr, ", ");
  }
  fprintf(stderr, ")\n");
}

#define SEEN_MAX 128
static u32 g_seen[SEEN_MAX];
static int g_seen_count;

static void unknown(u32 key, int argc) {
  for (int i = 0; i < g_seen_count; ++i)
    if (g_seen[i] == key) return;
  if (g_seen_count < SEEN_MAX) g_seen[g_seen_count++] = key;
  fprintf(stderr, "[asmc] key=%u argc=%d\n", key, argc);
}

/* ----------------------------------------------------------------- dispatch -- */

static double eval(u32 key, u32 sigp, u32 argbuf) {
  Arg a[ARG_MAX];
  int n = argbuf ? decode(sigp, argbuf, a) : 0;

  /* The key is an index into the `Gr` closure table in WebClient.js for the
   * pinned build, not a wasm index, and the table changes every client build.
   * The 1ef keys below are 55 entries, 9,098,847-9,120,436; the live
   * aef21dbbee1e453e table is 59 entries, 9,165,958-9,187,167 (added at the
   * end of this switch).  The 1ef keys never fire on aef, so performance.now()
   * and the loading-status hook silently returned 0 until the aef cases were
   * added.  Re-extract on every engine update; a wrong key is silent (it
   * falls through to unknown() and returns 0). See
   * docs/ENGINE-SOURCE.md, "The asm-const keys are the Gr closure table". */
  switch (key) {
    /* clock / environment */
    case 9099687: return now_ms();                  /* performance.now() */
    case 9099790: return 0.0;                       /* wasmPreInitTime */
    case 9098847: return 0.0;                       /* navigator.webdriver */
    case 9098887:                                   /* main() entered */
      fprintf(stderr, "[asm] main entered\n");
      return 0.0;
    case 9119603: return 0.0;                       /* HaveOffsetConverter */
    case 9120436: return (double)random_u32();      /* getRandomValue */
    case 9119660:                                   /* install random helper */
      emit("random_init", a, n);
      return 0.0;

    /* engine -> page hooks */
    case 9099118: {                                 /* loading status */
      fprintf(stderr, "[asm] loading %s source=%d msg=\"%s\" err=%d status=%d\n",
              (n > 0 && a[0].v.i) ? "FAILURE" : "status",
              n > 1 ? arg_int(&a[1]) : -1,
              n > 2 ? guest_str(a[2].v.p) : "",
              n > 3 ? arg_int(&a[3]) : -1,
              n > 4 ? arg_int(&a[4]) : -1);
#ifdef WEBLOX_IMPORT_TRACE
      weblox_import_trace_dump();
#endif
      return 0.0;
    }
    case 9099717:                                   /* join failed */
      fprintf(stderr, "[asm] JOIN FAILED statusCode=%d\n",
              n ? arg_int(&a[0]) : -1);
      return 0.0;
    case 9099518:                                   /* teleport failed */
      fprintf(stderr, "[asm] TELEPORT FAILED statusCode=%d\n",
              n ? arg_int(&a[0]) : -1);
      return 0.0;
    case 9111863:                                   /* crash report hook */
      fprintf(stderr, "[asm] CRASH type=\"%s\" msg=\"%s\"\n",
              n > 0 ? guest_str(a[0].v.p) : "",
              n > 1 ? guest_str(a[1].v.p) : "");
      return 0.0;
    case 9099832:                                   /* onExperienceJoined */
      fprintf(stderr, "[asm] EXPERIENCE JOINED\n");
      return 0.0;
    case 9099052:                                   /* onExperienceLeft */
      fprintf(stderr, "[asm] EXPERIENCE LEFT\n");
      return 0.0;
    case 9099595:                                   /* loading screen removed */
      fprintf(stderr, "[asm] loading screen removed\n");
      return 0.0;
    case 9099902:                                   /* leave */
    case 9099404:                                   /* native exit */
    case 9099461:                                   /* native exit */
      fprintf(stderr, "[asm] exit (%u)\n", key);
      return 0.0;
    case 9119097:                                   /* CORS header warning */
      fprintf(stderr, "[asm] cors: non-allowlisted header %s\n",
              n ? guest_str(a[0].v.p) : "");
      return 0.0;
    case 9111537:                                   /* fullscreen toggle */
      fprintf(stderr, "[asm] fullscreen toggle requested\n");
      return 0.0;

    /* FMOD: the mixer lives in an AudioWorklet we do not have; the driver
     * only needs a plausible sample rate and "no worklet".  The 1ef audio
     * closures are the 9112xxx-9118xxx range; f807's 868xxxx keys are gone. */
    case 9115514:
    case 9117655:
    case 9118217: return 48000.0;                   /* sample rate */
    case 9111979: return 0.0;                       /* DSP size override */
    case 9112441:
    case 9112730:
    case 9113734:
    case 9113952:
    case 9114224:
    case 9114286:
    case 9114701:
    case 9115094:
    case 9115715:
    case 9115926:
    case 9116344:
    case 9116868:
    case 9117251:
    case 9117293:
    case 9117579:
    case 9117632:
    case 9117856:
    case 9117920:
    case 9118195:
    case 9118423: return 0.0;

    /* webview / tab prompts, WebGPU probes and page-only settings: no
     * observable effect in the native host. */
    case 9099953:
    case 9102932:
    case 9103046:
    case 9103637:
    case 9104828:
    case 9106623:
    case 9107053:
    case 9118661:
    case 9118718:
    case 9118945:
    case 9119019:
    case 9119194: return 0.0;

    /* aef21dbbee1e453e (0.749): the page closure table from the working
     * Deno host's WebClient.js (59 entries, 9,165,958-9,187,167).  The 1ef
     * keys above never fire on this engine; these are the keys it actually
     * calls.  performance.now() and the loading-status hook are load-bearing
     * (the engine calls 9166919 and 9166367); the rest only need a plausible
     * return value. */
    case 9166075: return 0.0;                        /* __wasmPreInitTime */
    case 9166653: return 0.0;                        /* navigator.webdriver */
    case 9166919: return now_ms();                    /* performance.now() */
    case 9166367:                                    /* engine loading status */
      fprintf(stderr, "[asm] loading %s source=%s msg=\"%s\" err=%d status=%d\n",
              (n > 0 && a[0].v.i) ? "FAILURE" : "status",
              n > 1 ? (a[1].v.i == 1 ? "join" :
                       a[1].v.i == 2 ? "teleport" : "gui-service") : "?",
              n > 2 ? guest_str(a[2].v.p) : "",
              n > 3 ? arg_int(&a[3]) : -1,
              n > 4 ? arg_int(&a[4]) : -1);
      return 0.0;
    case 9166949:
      fprintf(stderr, "[asm] EXPERIENCE JOINED\n");
      return 0.0;
    case 9186568:
      /* `Gr[9186568]` is
       * `console.warn("[wasm-cors] engine sent non-allowlisted request
       * header: " + S(e))`.  The engine's HTTP worker calls it once per
       * fetch record that carries such a header, immediately before its
       * `emscripten_start_fetch` burst, so it is the earliest visible
       * sign that a worker is building requests at all. */
      fprintf(stderr, "[asm] cors: non-allowlisted header %s\n",
              n ? guest_str(a[0].v.p) : "");
      return 0.0;
    case 9166117:
      fprintf(stderr, "[asm] EXPERIENCE LEFT\n");
      return 0.0;
    case 9166183:
      fprintf(stderr, "[asm] loading screen removed\n");
      return 0.0;
    case 9167019:
      fprintf(stderr, "[asm] main entered\n");
      return 0.0;
    case 9166693: return 0.0;                        /* clear session marker */
    case 9165958:
    case 9166015:
    case 9166275:
    case 9166785:
    case 9166842:
    case 9167184:
    case 9167235:
      fprintf(stderr, "[asm] exit request (%u)\n", key);
      return 0.0;
    case 9187131: return (double)random_u32();       /* getRandomValue */
    case 9187167: return 0.0;                        /* install random helper */
    case 9186665: return 0.0;                        /* wasmOffsetConverter probe */
    case 9186433: return 0.0;                        /* preinitialized WebGPU */
    case 9185412:
    case 9185618:
    case 9181895: return 48000.0;                    /* audio sample rate */

    default:
      if (key >= 9165958u && key <= 9187167u) return 0.0;
      unknown(key, n);
      return 0.0;
  }
}

u32 w2c_env_emscripten_asm_const_int(struct w2c_env* env, u32 key, u32 sig,
                                     u32 buf) {
  WEBLOX_IMPORT_TRACE_CALL(
      "w2c_env_emscripten_asm_const_int", (u64)(uintptr_t)env, (u64)key, (u64)sig, (u64)buf);
  (void)env;
  return (u32)eval(key, sig, buf);
}

f64 w2c_env_emscripten_asm_const_double(struct w2c_env* env, u32 key, u32 sig,
                                        u32 buf) {
  WEBLOX_IMPORT_TRACE_CALL(
      "w2c_env_emscripten_asm_const_double", (u64)(uintptr_t)env, (u64)key, (u64)sig, (u64)buf);
  (void)env;
  return eval(key, sig, buf);
}

u32 w2c_env_emscripten_asm_const_int_sync_on_main_thread(struct w2c_env* env,
                                                         u32 key, u32 sig,
                                                         u32 buf) {
  WEBLOX_IMPORT_TRACE_CALL(
      "w2c_env_emscripten_asm_const_int_sync_on_main_thread", (u64)(uintptr_t)env, (u64)key, (u64)sig, (u64)buf);
  return w2c_env_emscripten_asm_const_int(env, key, sig, buf);
}

void w2c_env_emscripten_asm_const_async_on_main_thread(struct w2c_env* env,
                                                       u32 key, u32 sig,
                                                       u32 buf) {
  WEBLOX_IMPORT_TRACE_CALL(
      "w2c_env_emscripten_asm_const_async_on_main_thread", (u64)(uintptr_t)env, (u64)key, (u64)sig, (u64)buf);
  (void)w2c_env_emscripten_asm_const_int(env, key, sig, buf);
}
