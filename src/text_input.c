// Text-input imports.  The browser implementation is a DOM <input>/<textarea>
// overlay; there is no native equivalent, so this file keeps the same
// observable state machine (text, selection, focus, rect, colours, alignment)
// and starts/stops SDL text input when focus changes.  The browser's DOM does
// the actual editing and the engine syncs afterwards; the host performs those
// edits on the shadow value and calls the same exports.
#include "host.h"
#include "guest.h"
#include "text_input.h"
#include "window.h"
#include "abort_debug.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(WEBLOX_HAVE_SDL3)
#include <SDL3/SDL.h>
#endif

#define TI_TEXT_MAX 8192
#define TI_NAME_MAX 96

static struct {
  char text[TI_TEXT_MAX];
  u32 text_len;
  int focused;
  int multiline;
  int password;
  int overlay;
  u32 sel_start, sel_end;
  u32 anchor, caret; /* DOM-style selection: anchor stays put on shift+arrow */
  int composing;
  u32 comp_start, comp_end;
  char preedit[TI_TEXT_MAX];
  u32 preedit_len;
  char replaced[TI_TEXT_MAX];
  u32 replaced_len;
  float rect[4];
  float color[4];
  char halign[16];
  char valign[16];
  char font[TI_NAME_MAX];
  float font_size;
  u32 font_weight;
  int font_italic;
} g_ti;

/* WC_TI_LOG=1 traces the DOM text-input contract: which text box the engine
 * selects, when it focuses it, what it asks back, and what it syncs.  This is
 * the fastest way to tell a missing focus from a missing text delivery. */
static int ti_log_on(void) {
  static int cached = -1;
  if (cached < 0) {
    const char* e = getenv("WC_TI_LOG");
    cached = e && *e && strcmp(e, "0") != 0;
  }
  return cached;
}

#define TI_LOG(...)                                                            \
  do {                                                                         \
    if (ti_log_on()) {                                                         \
      fprintf(stderr, __VA_ARGS__);                                            \
      fflush(stderr);                                                          \
    }                                                                          \
  } while (0)

// WebKeyboard writes the encoded value with HEAPU8.set(value, ptr): exactly
// `len` bytes, no NUL terminator.  Match that byte-for-byte.
static void copy_out(u32 addr, const char* s, u32 len) {
  unsigned char* p = guest_ptr(addr, len);
  if (!p || !len) return;
  memcpy(p, s, len);
}

// Byte length of the UTF-8 code point that ends just before `i`.
static size_t utf8_prev(const char* s, size_t i) {
  if (i == 0) return 0;
  --i;
  while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) --i;
  return i;
}

// Byte offset just past the UTF-8 code point that starts at `i`.
static size_t utf8_next(const char* s, size_t len, size_t i) {
  if (i >= len) return len;
  ++i;
  while (i < len && ((unsigned char)s[i] & 0xC0) == 0x80) ++i;
  return i;
}

static void ti_range(u32* start, u32* end) {
  u32 a = g_ti.anchor > g_ti.text_len ? g_ti.text_len : g_ti.anchor;
  u32 b = g_ti.caret > g_ti.text_len ? g_ti.text_len : g_ti.caret;
  *start = a < b ? a : b;
  *end = a < b ? b : a;
}

// Publish the shadow value to the engine the way WebKeyboard's input event
// handler does: pendingBytes is the whole value, and the export receives byte
// lengths, not pointers.
static void ti_notify(void) {
  ti_range(&g_ti.sel_start, &g_ti.sel_end);
  if (!weblox_instance) return;
  w2c_WebClient_on_virtual_text_changed(weblox_instance, g_ti.text_len,
                                        g_ti.sel_start, g_ti.sel_end);
  TI_LOG("[ti] virtual text=\"%s\" len=%u sel=%u..%u\n", g_ti.text,
         g_ti.text_len, g_ti.sel_start, g_ti.sel_end);
}

// Remove the pre-edit range, if one is still where it was inserted.  A sync
// from the engine can normalise the value; the memcmp keeps us from cutting
// text the engine changed under us.
/* Remove the pre-edit at comp_start.  `restore` puts back the text the
 * pre-edit replaced (IME cancel); `keep_replaced` keeps that snapshot across
 * successive SDL_EVENT_TEXT_EDITING updates.  The memcmp avoids cutting text
 * the engine changed under us. */
static void ti_drop_preedit(int restore, int keep_replaced) {
  if (!g_ti.composing) return;
  u32 start = g_ti.comp_start;
  u32 len = g_ti.preedit_len;
  int removed = 0;
  if (len && start <= g_ti.text_len && len <= g_ti.text_len - start &&
      memcmp(g_ti.text + start, g_ti.preedit, len) == 0) {
    memmove(g_ti.text + start, g_ti.text + start + len,
            g_ti.text_len - (start + len));
    g_ti.text_len -= len;
    g_ti.text[g_ti.text_len] = 0;
    removed = 1;
  }
  if (restore && removed && g_ti.replaced_len) {
    u32 rl = g_ti.replaced_len;
    size_t room = (size_t)(TI_TEXT_MAX - 1 - g_ti.text_len);
    if (rl > room) rl = (u32)room;
    memmove(g_ti.text + start + rl, g_ti.text + start,
            g_ti.text_len - start);
    memcpy(g_ti.text + start, g_ti.replaced, rl);
    g_ti.text_len += rl;
    g_ti.text[g_ti.text_len] = 0;
    g_ti.anchor = g_ti.caret = start + rl;
  } else {
    g_ti.anchor = g_ti.caret =
        start <= g_ti.text_len ? start : g_ti.text_len;
  }
  g_ti.composing = 0;
  g_ti.comp_start = g_ti.comp_end = 0;
  g_ti.preedit_len = 0;
  g_ti.preedit[0] = 0;
  if (!keep_replaced) {
    g_ti.replaced_len = 0;
    g_ti.replaced[0] = 0;
  }
}

// The browser owns editing in a DOM <input>: the input's value changes, then
// WebKeyboard sets `pendingBytes` to the encoded value and calls the engine's
// on_virtual_text_changed(byte_len, sel_start_bytes, sel_end_bytes) export.
// The engine processes that flag on its next turn, pulls the value with
// copy_pending_text(), and syncs its normalized text back.
//
// The native host has no DOM, so SDL text input is applied to the shadow value
// here and the same export is called.  copy_pending_text() below returns the
// whole shadow value, exactly like pendingBytes.
void weblox_text_input_commit(const char* utf8) {
  if (!utf8 || !*utf8 || !g_ti.focused) return;
  if (!g_ti.multiline && (utf8[0] == '\r' || utf8[0] == '\n')) return;

  ti_drop_preedit(0, 0);

  size_t add = strlen(utf8);
  u32 start, end;
  ti_range(&start, &end);

  size_t room = (size_t)(TI_TEXT_MAX - 1 - (g_ti.text_len - (end - start)));
  if (add > room) add = room;

  memmove(g_ti.text + start + add, g_ti.text + end, g_ti.text_len - end);
  memcpy(g_ti.text + start, utf8, add);
  g_ti.text_len = g_ti.text_len - (end - start) + (u32)add;
  g_ti.text[g_ti.text_len] = 0;
  g_ti.anchor = g_ti.caret = start + (u32)add;

  ti_notify();
}

// SDL_EVENT_TEXT_EDITING: IME pre-edit text (candidates, pinyin, kana, ...).
// A browser shows it inside the focused input's value while composition is
// active; the engine sees that value and is told it is composing.  Keep the
// pre-edit as a replaceable suffix of the shadow value.
void weblox_text_input_preedit(const char* utf8) {
  if (!utf8 || !g_ti.focused) return;
  if (!*utf8) {
    weblox_text_input_cancel_preedit();
    return;
  }
  const int was_composing = g_ti.composing;
  if (was_composing) ti_drop_preedit(0, 1);

  u32 start, end;
  ti_range(&start, &end);
  if (!was_composing) {
    g_ti.replaced_len = end - start;
    if (g_ti.replaced_len)
      memcpy(g_ti.replaced, g_ti.text + start, g_ti.replaced_len);
  }
  size_t add = strlen(utf8);
  size_t room = (size_t)(TI_TEXT_MAX - 1 - (g_ti.text_len - (end - start)));
  if (add > room) add = room;
  if (add >= sizeof g_ti.preedit) add = sizeof g_ti.preedit - 1;

  memmove(g_ti.text + start + add, g_ti.text + end, g_ti.text_len - end);
  memcpy(g_ti.text + start, utf8, add);
  g_ti.text_len = g_ti.text_len - (end - start) + (u32)add;
  g_ti.text[g_ti.text_len] = 0;

  memcpy(g_ti.preedit, utf8, add);
  g_ti.preedit[add] = 0;
  g_ti.preedit_len = (u32)add;
  g_ti.comp_start = start;
  g_ti.comp_end = start + (u32)add;
  g_ti.anchor = g_ti.caret = g_ti.comp_end;
  g_ti.composing = 1;

  ti_notify();
}

void weblox_text_input_cancel_preedit(void) {
  if (!g_ti.composing) return;
  ti_drop_preedit(1, 0);
  ti_notify();
}

int weblox_text_input_composing(void) { return g_ti.composing; }

// Backspace/Delete and caret movement.  In the browser these are default
// actions of the focused DOM input; the engine only sees the resulting input
// event, so the host performs the same edit on the shadow value.
void weblox_text_input_key(int key, int shift) {
  if (!g_ti.focused) return;
  if (g_ti.composing) return; /* SDL updates the pre-edit itself */

  u32 start, end;
  ti_range(&start, &end);

  switch (key) {
    case WEBLOX_TI_KEY_LEFT:
      g_ti.caret = (u32)utf8_prev(g_ti.text, start);
      if (!shift) g_ti.anchor = g_ti.caret;
      break;
    case WEBLOX_TI_KEY_RIGHT:
      g_ti.caret = (u32)utf8_next(g_ti.text, g_ti.text_len, end);
      if (!shift) g_ti.anchor = g_ti.caret;
      break;
    case WEBLOX_TI_KEY_HOME:
      g_ti.caret = 0;
      if (!shift) g_ti.anchor = 0;
      break;
    case WEBLOX_TI_KEY_END:
      g_ti.caret = g_ti.text_len;
      if (!shift) g_ti.anchor = g_ti.text_len;
      break;
    case WEBLOX_TI_KEY_BACKSPACE:
    case WEBLOX_TI_KEY_DELETE: {
      if (start == end) {
        if (key == WEBLOX_TI_KEY_BACKSPACE)
          start = (u32)utf8_prev(g_ti.text, start);
        else
          end = (u32)utf8_next(g_ti.text, g_ti.text_len, end);
      }
      if (end > start) {
        memmove(g_ti.text + start, g_ti.text + end, g_ti.text_len - end);
        g_ti.text_len -= end - start;
        g_ti.text[g_ti.text_len] = 0;
      }
      g_ti.anchor = g_ti.caret = start;
      break;
    }
    default:
      return;
  }

  ti_notify();
}

int weblox_text_input_focused(void) { return g_ti.focused; }
int weblox_text_input_multiline(void) { return g_ti.multiline; }

void w2c_env_choose_current_text_input(struct w2c_env* env, u32 kind_ptr,
                                       u32 multiline, u32 password) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_choose_current_text_input",
                           (u64)(uintptr_t)env, (u64)kind_ptr, (u64)multiline,
                           (u64)password);
  (void)env;
  g_ti.multiline = multiline != 0;
  g_ti.password = password != 0;
  TI_LOG("[ti] choose kind=%s multiline=%u password=%u\n",
         kind_ptr ? guest_str(kind_ptr) : "", multiline, password);
}

void w2c_env_focus_text_input(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_focus_text_input", (u64)(uintptr_t)env);
  (void)env;
  g_ti.focused = 1;
  TI_LOG("[ti] focus text_len=%u\n", g_ti.text_len);
#if defined(WEBLOX_HAVE_SDL3)
  void* win = weblox_window_handle();
  if (win) {
    SDL_StartTextInput((SDL_Window*)win);
    if (g_ti.rect[2] > 1 && g_ti.rect[3] > 1) {
      SDL_Rect r;
      r.x = (int)g_ti.rect[0];
      r.y = (int)g_ti.rect[1];
      r.w = (int)g_ti.rect[2];
      r.h = (int)g_ti.rect[3];
      SDL_SetTextInputArea((SDL_Window*)win, &r, 0);
    }
  }
#endif
}

void w2c_env_blur_text_input(struct w2c_env* env) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_blur_text_input", (u64)(uintptr_t)env);
  (void)env;
  g_ti.focused = 0;
  if (g_ti.composing) ti_drop_preedit(0, 0);
  TI_LOG("[ti] blur text_len=%u\n", g_ti.text_len);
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
  g_ti.anchor = g_ti.caret = 0;
  g_ti.sel_start = g_ti.sel_end = 0;
  g_ti.composing = 0;
  g_ti.comp_start = g_ti.comp_end = 0;
  g_ti.preedit_len = 0;
  g_ti.replaced_len = 0;
  g_ti.text[0] = 0;
  g_ti.preedit[0] = 0;
  g_ti.replaced[0] = 0;
  TI_LOG("[ti] reset\n");
}

void w2c_env_copy_pending_text(struct w2c_env* env, u32 ptr) {
  WEBLOX_IMPORT_TRACE_CALL("w2c_env_copy_pending_text", (u64)(uintptr_t)env,
                           (u64)ptr);
  (void)env;
  /* WebKeyboard's `pendingBytes` is the input's whole value.  The host keeps
   * that value in the shadow text, so this is the entire copy. */
  TI_LOG("[ti] copy ptr=%#x text=\"%s\" len=%u\n", ptr, g_ti.text,
         g_ti.text_len);
  copy_out(ptr, g_ti.text, g_ti.text_len);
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
  /* The engine passes the caret (and an optional selection end) in UTF-8 byte
   * offsets.  When the end is behind the caret, treat it as "no selection"
   * and place the caret at the reported offset, which is what the DOM does. */
  u32 caret = len <= n ? len : n;
  u32 end = sel_end <= n ? sel_end : caret;
  if (end < caret) end = caret;
  g_ti.anchor = caret;
  g_ti.caret = end;
  g_ti.sel_start = caret;
  g_ti.sel_end = end;
  /* If the engine synced while a pre-edit was visible, keep it only when the
   * text still contains it; otherwise the engine normalised it away. */
  if (g_ti.composing) {
    if (g_ti.preedit_len &&
        g_ti.comp_start + g_ti.preedit_len <= n &&
        memcmp(g_ti.text + g_ti.comp_start, g_ti.preedit,
               g_ti.preedit_len) == 0) {
      g_ti.comp_end = g_ti.comp_start + g_ti.preedit_len;
    } else {
      g_ti.composing = 0;
      g_ti.comp_start = g_ti.comp_end = 0;
      g_ti.preedit_len = 0;
      g_ti.preedit[0] = 0;
    }
  }
  TI_LOG("[ti] sync text=\"%s\" len=%u sel_end=%u\n", g_ti.text, len, sel_end);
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
  if (x != g_ti.rect[0] || y != g_ti.rect[1] || w != g_ti.rect[2] ||
      h != g_ti.rect[3])
    TI_LOG("[ti] rect x=%.1f y=%.1f w=%.1f h=%.1f\n", x, y, w, h);
  g_ti.rect[0] = x;
  g_ti.rect[1] = y;
  g_ti.rect[2] = w;
  g_ti.rect[3] = h;
#if defined(WEBLOX_HAVE_SDL3)
  /* Put the IME candidate window against the engine's box.  SDL takes window
   * coordinates and a caret offset inside the box. */
  void* win = weblox_window_handle();
  if (win && g_ti.focused) {
    SDL_Rect r;
    r.x = (int)x;
    r.y = (int)y;
    r.w = (int)(w > 1 ? w : 1);
    r.h = (int)(h > 1 ? h : 1);
    /* SDL's cursor is a pixel offset from rect.x, not a byte index.  The
     * engine does not expose the caret's pixel position, so estimate it from
     * the font size and the code points before the caret. */
    u32 at = g_ti.caret <= g_ti.text_len ? g_ti.caret : 0;
    int chars = 0;
    for (u32 i = 0; i < at; ++i)
      if (((unsigned char)g_ti.text[i] & 0xC0) != 0x80) ++chars;
    float em = g_ti.font_size > 1.0f ? g_ti.font_size : 16.0f;
    int cursor = (int)((float)chars * em * 0.5f);
    if (cursor > r.w) cursor = r.w;
    SDL_SetTextInputArea((SDL_Window*)win, &r, cursor);
  }
#endif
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

/* ------------------------------------------------------------------------- */
/* Offline contract test                                                     */
/* ------------------------------------------------------------------------- */

static int ti_expect(int* fails, const char* what, const char* want) {
  if (strcmp(g_ti.text, want) == 0) return 0;
  fprintf(stderr, "[input-test] %s: got \"%s\", want \"%s\"\n", what,
          g_ti.text, want);
  ++*fails;
  return 1;
}

int weblox_text_input_self_test(void) {
  int fails = 0;

  memset(&g_ti, 0, sizeof g_ti);
  g_ti.focused = 1;
  weblox_text_input_commit("abc");
  weblox_text_input_key(WEBLOX_TI_KEY_BACKSPACE, 0);
  ti_expect(&fails, "backspace", "ab");

  memset(&g_ti, 0, sizeof g_ti);
  g_ti.focused = 1;
  weblox_text_input_commit("ab");
  weblox_text_input_key(WEBLOX_TI_KEY_LEFT, 0);
  weblox_text_input_commit("X");
  ti_expect(&fails, "left insert", "aXb");

  memset(&g_ti, 0, sizeof g_ti);
  g_ti.focused = 1;
  weblox_text_input_commit("ab");
  weblox_text_input_key(WEBLOX_TI_KEY_HOME, 0);
  weblox_text_input_key(WEBLOX_TI_KEY_DELETE, 0);
  ti_expect(&fails, "home delete", "b");

  memset(&g_ti, 0, sizeof g_ti);
  g_ti.focused = 1;
  weblox_text_input_commit("aé");
  weblox_text_input_key(WEBLOX_TI_KEY_BACKSPACE, 0);
  ti_expect(&fails, "utf8 backspace", "a");

  memset(&g_ti, 0, sizeof g_ti);
  g_ti.focused = 1;
  g_ti.multiline = 1;
  weblox_text_input_commit("a\nb");
  ti_expect(&fails, "multiline newline", "a\nb");

  memset(&g_ti, 0, sizeof g_ti);
  g_ti.focused = 1;
  weblox_text_input_commit("ab");
  weblox_text_input_preedit("に");
  weblox_text_input_commit("日本");
  ti_expect(&fails, "ime commit", "ab日本");

  memset(&g_ti, 0, sizeof g_ti);
  g_ti.focused = 1;
  weblox_text_input_commit("ab");
  weblox_text_input_preedit("に");
  weblox_text_input_cancel_preedit();
  ti_expect(&fails, "ime cancel", "ab");

  memset(&g_ti, 0, sizeof g_ti);
  g_ti.focused = 1;
  weblox_text_input_commit("abc");
  weblox_text_input_key(WEBLOX_TI_KEY_HOME, 0);
  weblox_text_input_key(WEBLOX_TI_KEY_RIGHT, 1);
  weblox_text_input_preedit("に");
  weblox_text_input_cancel_preedit();
  ti_expect(&fails, "ime cancel restores selection", "abc");

  memset(&g_ti, 0, sizeof g_ti);
  return fails ? 1 : 0;
}
