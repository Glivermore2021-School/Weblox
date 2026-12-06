# Input: the browser is part of the contract

The engine is the browser client compiled to wasm. Keyboard layout, text
editing, pointer lock and gamepad mapping are the browser's job in the web
build. The host's imports *are* that browser, so fidelity is measured in the
event objects the engine reads, not in how many imports return success.

## What the engine reads now

`src/window_sdl.c` fills Emscripten's `EmsKeyboard` on every SDL key down/up and
dispatches it to the engine's keydown/keyup callbacks. Implemented on
2026-12-06:

| Field | Value |
| --- | --- |
| `code` | physical DOM name: `KeyW`, `Digit1`, `ArrowLeft`, `Space`, `Numpad1`, `ShiftLeft` |
| `key` | produced character/layout value: `w`, `W`, `!`, `/`, or `ArrowLeft`, `Enter`, ` ` |
| `keyCode` | legacy US virtual key: A-Z 65-90, 0-9 48-57, `/` 191, `;` 186, numpad 96-111, modifiers |
| `charCode` | keyCode while printable on keydown; 0 otherwise |
| `location` | 0 standard, 1 left, 2 right, 3 numpad |
| `repeat` | SDL repeat flag |

`code` is derived from the SDL scancode, so it is the same physical key on
AZERTY, Dvorak and JIS. `key` comes from `SDL_GetKeyFromScancode()` with the
event's modifiers.

Before this, `code` was `SDL_GetScancodeName()` (`W`, `Up`), `key` was
`SDL_GetKeyName()` (`W`, `Left`), `keyCode` was 0 for every punctuation key and
the numpad, and `location` never reported a numpad. A binding table keyed on
`code` never matched WASD or the arrows.

## Text input

`src/text_input.c` mirrors the overlay's observable state (text, selection,
focus, rect, colours, alignment). In the browser the `<input>`/`<textarea>`
performs Backspace, Delete, arrows, Home/End, selection and clipboard; the
engine syncs after each DOM edit. The host now performs the same edits on the
shadow value and publishes it through
`on_virtual_text_changed(byte_len, sel_start, sel_end)`;
`copy_pending_text()` returns the whole value, like WebKeyboard's
`pendingBytes`, not a one-shot chunk.

Implemented: UTF-8 caret movement, Shift+arrow selection, Backspace/Delete,
Home/End, single-line Enter (`on_return_pressed()`), multiline Enter (newline).
Not implemented: Ctrl+A/C/X/V, word delete, drag selection, and drawing the
caret or the box (the engine renders those).

## IME

`SDL_EVENT_TEXT_EDITING` inserts the pre-edit at the selection and
`SDL_EVENT_TEXT_INPUT` replaces it with the committed text. A keydown/keyup
while composing is not sent to the engine as game input; Escape cancels the
composition. `SDL_SetTextInputArea()` is called from
`update_text_box_rect()` so the candidate window can follow the box. The
candidate list event (`SDL_EVENT_TEXT_EDITING_CANDIDATES`) is ignored, and the
rect is passed in CSS coordinates without a device-pixel-ratio scale.

## Pointer lock

`emscripten_request_pointerlock` now enables
`SDL_SetWindowRelativeMouseMode(g_window, true)` and returns 0;
`emscripten_exit_pointerlock` turns it off. Before, it logged `not available
natively` and returned **-5** (`EMSCRIPTEN_RESULT_FAILED_NOT_ALLOWED`). Window
focus loss also disables relative mode and stops text input.

## Fetch threading

`weblox_http_pump` was called only from the main loop, while the engine fetches
on a worker (`[fib] init ... tid=140381429806784`; main/GL
`140392686708992`). The completion queue and response-header table were
process-global (`static cb_t g_cb`, one spinlock), so a worker fetch would have
been delivered on main against main's instance. Both are now `_Thread_local`,
and `weblox_worker_service` drains the worker's queue. This is the part of the
out-of-tree 0002 series that matches browser semantics; the series' root-stack
and deferred-ring changes were not ported.

## Remaining gaps

- `key` for punctuation and digits uses the US ASCII pairs (`Shift+1` is `!`),
  so a non-US layout's punctuation character is approximated. `code` is still
  correct on every layout.
- `charCode` is the printable keyCode on keydown; Chrome sends 0 on keydown and
  a nonzero `charCode` only on keypress, which the host does not dispatch.
- Ctrl+A/C/X/V and word delete are not implemented; chat paste does not work.
- Gamepad status is polled through `emscripten_get_gamepad_status`; there are
  no button/axis events. Touch/pen carry no pressure or tilt.
- No keypress callback is registered, so the engine sees keydown/keyup only.

## Tests

Offline, no engine, window or guest memory:

```
$ ./build-local/weblox --input-test
INPUT_OK
```

It asserts `KeyW`/`w`/87, `Shift+W`/`W`/87, `Shift+1`/`!`/49, `Slash`/`/`/191,
`Semicolon`/`;`/186, `Space`/` `/32, `ArrowLeft`/37, `Numpad1`/97/location 3,
`F5`/116, `Enter`/13 and `Backspace`/8, then the editing cases
`abc`→Backspace→`ab`, `Left`+`X`→`aXb`, `Home`+Delete→`b`, UTF-8 backspace,
multiline newline, IME commit, IME cancel, and IME cancel restoring a replaced
selection.

The engine still instantiates:

```
$ ./build-local/weblox --self-test
SMOKE_OK mem=4294967296
```

Live X11 run, place 1818, real XTest keystrokes:

```
[key] down key=w code=KeyW keyCode=87 charCode=87 loc=0 repeat=0
[key] down key=a code=KeyA keyCode=65 charCode=65 loc=0 repeat=0
[key] down key=ArrowLeft code=ArrowLeft keyCode=37 charCode=37 loc=0 repeat=0
[key] down key=/ code=Slash keyCode=191 charCode=0 loc=0 repeat=0
[key] down key=Backspace code=Backspace keyCode=8 charCode=0 loc=0 repeat=0
```

That 30 s run was still loading assets, so no text box focused and `[ti]`
stayed empty; the chat editing path is covered by `--input-test`, not by a live
join yet.

Thread-local fetch queue, measured with `WC_HTTP_THREAD_LOG=1` on the same
place:

```
[http] queued fetch=51674536 cb=153945 on thread=140381429806784
[http] deliver fetch=51674536 cb=153945 on thread=140381429806784
```

22 queued/deliver pairs, all on the worker; zero on the GL thread; exit 0, no
trap.

## The five out-of-tree patches

Triage against HEAD on 2026-12-06; their base `57e3487` is 21 commits behind,
so none applies with `git am`.

- **0004 DOM key fields + text editing** — ported (this change).
- **0002 fetch completions on the initiating thread** — the thread-local queue
  and worker pump are ported and measured; the root-stack/deferred-ring half
  was not.
- **0003 parked turn root + persistent crash reports** — not ported; diagnostics
  only, still worth doing for the RSL blocker.
- **0001 WebGPU world render** and **0005 receive queue** — superseded by HEAD
  (`916d374` and the growable `g_sigs` queue).
