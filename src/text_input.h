#ifndef WEBLOX_TEXT_INPUT_H
#define WEBLOX_TEXT_INPUT_H

// Feed an SDL_EVENT_TEXT_INPUT string into the same pending buffer that
// copy_pending_text() reads.  Composition/IME text arrives this way; ordinary
// key events are still driven by the engine's keydown handler.
void weblox_text_input_set_pending(const char* utf8);
int weblox_text_input_focused(void);

#endif
