# Input: the browser is part of the contract

The engine is the browser client compiled to wasm. Keyboard layout, text
editing, pointer lock and gamepad mapping are the browser's job in the web
build. The host's imports *are* that browser, so fidelity is measured in the
event objects the engine reads, not in how many imports return success.

## What the engine reads

`src/window_sdl.c` fills Emscripten's `EmsKeyboard` on every SDL key down/up and
dispatches it to the engine's keydown/keyup callbacks. Read from the code on
2026-12-06:

| Field | HEAD fills | DOM sends |
| --- | --- | --- |
| `code` | `SDL_GetScancodeName()`: `W`, `Up`, `Space` | `KeyW`, `ArrowUp`, `Space` |
| `key` | `SDL_GetKeyName()`: `W`, `Left` | the produced character (`w`, `W`, `@`) or `ArrowLeft` |
| `keyCode` | A-Z, 0-9, F1-F12, Enter/Esc/Backspace/Tab/Space/Delete/arrows | also punctuation (`/` = 191, `;` = 186, …), numpad 96-111, modifiers |
| `charCode` | `keyCode` while 32..126 on keydown | the typed character; 0 for non-printing keys |
| `location` | left/right modifiers only | 0 standard, 1 left, 2 right, 3 numpad |
| `repeat` | SDL repeat flag | same |

A binding table keyed on `code` never matches WASD or the arrows (`KeyW` versus
`W`), and `keyCode` is 0 for `/` and every punctuation key. These are host
synthesis errors, not engine bugs.

## Text input

`src/text_input.c` mirrors the overlay's observable state (text, selection,
focus, rect, colours, alignment). In the browser the `<input>`/`<textarea>`
performs Backspace, Delete, arrows, Home/End, selection and clipboard; the
engine syncs after each DOM edit. With no DOM element none of that editing
exists in the host, so the engine only sees committed
`SDL_EVENT_TEXT_INPUT` chunks. `SDL_EVENT_TEXT_EDITING` is not handled at all,
so IME pre-edit text never arrives; only the final commit does.

## Other input gaps

- `emscripten_request_pointerlock` logs `pointer lock requested (not available
  natively)` and returns **-5** (`EMSCRIPTEN_RESULT_FAILED_NOT_ALLOWED`);
  relative mouse motion is never enabled.
- Gamepad status is polled through `emscripten_get_gamepad_status`, and
  connect/disconnect carries a snapshot. `emscripten_sample_gamepad_data`
  returns 0; there are no button/axis events.
- Pen down/up/motion only switch the pointer source; no pen event object is
  dispatched, and touch points carry no pressure.
- `key` and `charCode` are derived from US keycodes, not the OS layout, so
  AZERTY/Dvorak/JIS produce the wrong character.

## The five out-of-tree patches

Triage against HEAD on 2026-12-06; their base `57e3487` is 21 commits behind,
so none applies with `git am` and each would be a port.

- **0004 DOM key fields + text editing** — the real fix; port it.
- **0002 fetch completions on the initiating thread** — HEAD's `http.c`
  completion queue is process-global (`static cb_t g_cb`), so a worker's fetch
  can complete on main; worth porting after a thread-affinity test.
- **0003 parked turn root + persistent crash reports** — diagnostics only.
- **0001 WebGPU world render** and **0005 receive queue** — superseded by HEAD
  (`916d374` and the growable `g_sigs` queue).

## Test before porting

Cheapest first: a `--input-test` mode that drives synthetic SDL events through
the mapping and the editing state machine and asserts the DOM fields, with no
engine; then one live join for WASD/arrows/chat; then a thread-affinity test for
0002 and a crash-injection test for 0003.

## Full coverage

1. One table for `code`/`keyCode` covering the full US layout, punctuation and
   numpad; `key` from the layout and modifier state.
2. An editing state machine with caret, selection, clipboard and word delete.
3. IME: `SDL_EVENT_TEXT_EDITING` for pre-edit, commit on `TEXT_INPUT`,
   `isComposing`, and `SDL_SetTextInputArea` from the engine's rect.
4. Pointer lock through `SDL_SetWindowRelativeMouseMode`, with relative motion.
5. Gamepad polling/events, hotplug, and SDL-to-DOM mapping.
6. Touch/pen pressure and tilt; focus loss releases keys and pointer lock.

Input is SDL on every platform, so the code is shared; the per-platform work is
keymaps, IME and gamepad mappings, plus the arm64/x64 legs when those exist.
