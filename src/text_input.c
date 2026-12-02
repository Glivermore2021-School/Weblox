// Text-input imports.  The browser implementation is a DOM <input>/<textarea>
// overlay; there is no native equivalent, so this file keeps the same
// observable state machine (text, selection, focus, rect, colours, alignment)
// and starts/stops SDL text input when focus changes.  The engine remains the
// source of truth for editing: it calls sync_text_and_pos() after every edit,
// exactly as it updates the DOM element in the browser.
#include "host.h"
#include "guest.h"
#include "text_input.h"
#include "window.h"
#include "abort_debug.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(WEBLOX_HAVE_SDL3)
#include <SDL3/SDL.h>
#endif

#define TI_TEXT_MAX 8192
#define TI_PENDING_MAX 2048
#define TI_NAME_MAX 96

static struct {
  char text[TI_TEXT_MAX];
  u32 text_len;
  char pending[TI_PENDING_MAX];
  u32 pending_len;
  int focused;
  int multiline;
  int password;
  int overlay;
  u32 sel_start, sel_end;
  float rect[4];
  float color[4];
  char halign[16];
  char valign[16];
  char font[TI_NAME_MAX];
  float font_size;
  u32 font_weight;
  int font_italic;
} g_ti;

static void copy_out(u32 addr, const char* s, u32 len) {
  unsigned char* p = guest_ptr(addr, len + 1);
  if (!p) return;
  if (len) memcpy(p, s, len);
  p[len] = 0;
}

void weblox_text_input_set_pending(const char* utf8) {
  if (!utf8) return;
  size_t n = strlen(utf8);
  if (n >= sizeof g_ti.pending) n = sizeof g_ti.pending - 1;
  memcpy(g_ti.pending, utf8, n);
  g_ti.pending[n] = 0;
  g_ti.pending_len = (u32)n;
}

int weblox_text_input_focused(void) { return g_ti.focused; }

void w2c_env_choose_current_text_input(struct w2c_env* env, u32 kind_ptr,
                                       u32 multiline, u32 password) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_choose_current_text_input",
                           (u64)(uintptr_t)env, (u64)kind_ptr, (u64)multiline,
                           (u64)password);
  (void)env;
  g_ti.multiline = multiline != 0;
  g_ti.password = password != 0;
}

void w2c_env_focus_text_input(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_focus_text_input", (u64)(uintptr_t)env);
  (void)env;
  g_ti.focused = 1;
#if defined(WEBLOX_HAVE_SDL3)
  void* win = weblox_window_handle();
  if (win) SDL_StartTextInput((SDL_Window*)win);
#endif
}

void w2c_env_blur_text_input(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_blur_text_input", (u64)(uintptr_t)env);
  (void)env;
  g_ti.focused = 0;
#if defined(WEBLOX_HAVE_SDL3)
  void* win = weblox_window_handle();
  if (win) SDL_StopTextInput((SDL_Window*)win);
#endif
}

void w2c_env_reset_current_text_input(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_reset_current_text_input",
                           (u64)(uintptr_t)env);
  (void)env;
  g_ti.focused = 0;
  g_ti.text_len = 0;
  g_ti.pending_len = 0;
  g_ti.text[0] = 0;
  g_ti.pending[0] = 0;
}

void w2c_env_copy_pending_text(struct w2c_env* env, u32 ptr) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_copy_pending_text", (u64)(uintptr_t)env,
                           (u64)ptr);
  (void)env;
  if (g_ti.pending_len) {
    copy_out(ptr, g_ti.pending, g_ti.pending_len);
    g_ti.pending_len = 0;
  } else {
    copy_out(ptr, g_ti.text, g_ti.text_len);
  }
}

void w2c_env_sync_text_and_pos(struct w2c_env* env, u32 text_ptr, u32 len,
                               u32 sel_end) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_sync_text_and_pos", (u64)(uintptr_t)env,
                           (u64)text_ptr, (u64)len, (u64)sel_end);
  (void)env;
  const char* src = (const char*)guest_ptr(text_ptr, len);
  if (!src) return;
  u32 n = len;
  if (n >= sizeof g_ti.text) n = sizeof g_ti.text - 1;
  memcpy(g_ti.text, src, n);
  g_ti.text[n] = 0;
  g_ti.text_len = n;
  g_ti.sel_start = len;
  g_ti.sel_end = sel_end;
}

void w2c_env_set_text_color(struct w2c_env* env, f32 r, f32 g, f32 b, f32 a) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_set_text_color", (u64)(uintptr_t)env,
                           (u64)r, (u64)g, (u64)b, (u64)a);
  (void)env;
  g_ti.color[0] = r;
  g_ti.color[1] = g;
  g_ti.color[2] = b;
  g_ti.color[3] = a;
}

void w2c_env_setup_font(struct w2c_env* env, u32 family_ptr, u32 url_ptr,
                        u32 weight, f32 size, u32 italic, u32 flag) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_setup_font", (u64)(uintptr_t)env,
                           (u64)family_ptr, (u64)url_ptr, (u64)weight,
                           (u64)size, (u64)italic, (u64)flag);
  (void)env;
  (void)url_ptr;
  (void)flag;
  snprintf(g_ti.font, sizeof g_ti.font, "%s", guest_str(family_ptr));
  g_ti.font_weight = weight;
  g_ti.font_size = size;
  g_ti.font_italic = italic != 0;
}

void w2c_env_update_text_box_rect(struct w2c_env* env, f32 x, f32 y, f32 w,
                                  f32 h) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_update_text_box_rect",
                           (u64)(uintptr_t)env, (u64)x, (u64)y, (u64)w,
                           (u64)h);
  (void)env;
  g_ti.rect[0] = x;
  g_ti.rect[1] = y;
  g_ti.rect[2] = w;
  g_ti.rect[3] = h;
}

void w2c_env_set_text_box_overlay(struct w2c_env* env, u32 overlay) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_set_text_box_overlay",
                           (u64)(uintptr_t)env, (u64)overlay);
  (void)env;
  g_ti.overlay = overlay != 0;
}

void w2c_env_set_text_box_horiz_alignment(struct w2c_env* env, u32 align_ptr) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_set_text_box_horiz_alignment",
                           (u64)(uintptr_t)env, (u64)align_ptr);
  (void)env;
  snprintf(g_ti.halign, sizeof g_ti.halign, "%s", guest_str(align_ptr));
}

void w2c_env_set_text_box_vert_alignment(struct w2c_env* env, u32 align_ptr) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_set_text_box_vert_alignment",
                           (u64)(uintptr_t)env, (u64)align_ptr);
  (void)env;
  snprintf(g_ti.valign, sizeof g_ti.valign, "%s", guest_str(align_ptr));
}
