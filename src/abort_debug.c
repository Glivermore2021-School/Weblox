// Implementation of the optional import tracer.  Included once, from
// imports.c, when WEBLOX_IMPORT_TRACE is defined.
#ifdef WEBLOX_IMPORT_TRACE

#include "abort_debug.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static weblox_trace_entry g_trace[WEBLOX_TRACE_SLOTS];
static unsigned g_trace_head;

/* WEBLOX_IMPORT_COVERAGE=1 prints every import the engine calls the first
 * time it calls it.  The trailing ring alone is not enough: the engine calls
 * emscripten_get_now on every turn, so the last 64 entries are all clock
 * reads and a missing import is indistinguishable from an unused one. */
#define WEBLOX_COVERAGE_MAX 512
static const char* g_seen[WEBLOX_COVERAGE_MAX];
static int g_seen_count;

static int coverage(void) {
  static int cached = -1;
  if (cached < 0) {
    const char* e = getenv("WEBLOX_IMPORT_COVERAGE");
    cached = e && *e && strcmp(e, "0") != 0;
  }
  return cached;
}

static void coverage_note(const char* name) {
  for (int i = 0; i < g_seen_count; ++i)
    if (g_seen[i] == name || strcmp(g_seen[i], name) == 0) return;
  if (g_seen_count == WEBLOX_COVERAGE_MAX) return;
  g_seen[g_seen_count++] = name;
  fprintf(stderr, "[imp ] %s\n", name);
}

void weblox_import_trace(const char* name, const u64* args, int nargs) {
  weblox_trace_entry* e = &g_trace[g_trace_head++ % WEBLOX_TRACE_SLOTS];
  e->name = name;
  e->nargs = nargs > WEBLOX_TRACE_ARGS ? WEBLOX_TRACE_ARGS : nargs;
  for (int i = 0; i < e->nargs; ++i) e->args[i] = args[i];
  if (coverage()) coverage_note(name);
}

void weblox_import_trace_dump(void) {
  fprintf(stderr, "[trace] last imports:");
  for (unsigned i = 0; i < WEBLOX_TRACE_SLOTS; ++i) {
    unsigned slot = (g_trace_head + i) % WEBLOX_TRACE_SLOTS;
    const weblox_trace_entry* e = &g_trace[slot];
    if (!e->name) continue;
    fprintf(stderr, "\n  %s(", e->name);
    for (int j = 0; j < e->nargs; ++j) {
      if (j) fprintf(stderr, ", ");
      fprintf(stderr, "0x%llx", (unsigned long long)e->args[j]);
    }
    fputs(")", stderr);
  }
  fputc('\n', stderr);
}

#endif  // WEBLOX_IMPORT_TRACE
