#ifndef WEBLOX_TEXT_INPUT_H
#define WEBLOX_TEXT_INPUT_H

// Apply an SDL_EVENT_TEXT_INPUT string at the current selection and notify the
// engine through on_virtual_text_changed(), mirroring the browser's DOM input.
// Composition/IME text arrives this way; ordinary key events are still driven
// by the engine's keydown handler.
void weblox_text_input_commit(const char* utf8);

// SDL_EVENT_TEXT_EDITING: the in-progress IME composition.  It is inserted at
// the selection as a replaceable pre-edit; the next commit replaces it.
void weblox_text_input_preedit(const char* utf8);
void weblox_text_input_cancel_preedit(void);
int weblox_text_input_composing(void);

// Editing keys the browser's <input> would handle itself: the shadow value and
// caret change locally, then the engine gets on_virtual_text_changed() exactly
// as it does after a DOM input event.
enum {
  WEBLOX_TI_KEY_BACKSPACE = 0,
  WEBLOX_TI_KEY_DELETE,
  WEBLOX_TI_KEY_LEFT,
  WEBLOX_TI_KEY_RIGHT,
  WEBLOX_TI_KEY_HOME,
  WEBLOX_TI_KEY_END
};
void weblox_text_input_key(int key, int shift);

int weblox_text_input_focused(void);
int weblox_text_input_multiline(void);

// Offline contract test for the editing state machine; returns 0 on success.
int weblox_text_input_self_test(void);

#endif
