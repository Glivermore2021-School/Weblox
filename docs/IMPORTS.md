# Import surface (pinned `1ef`)

**Build scope:** every count and behaviour here was measured against
`version-1ef59424f70d4932` (`WC.h` SHA-256 `d44188d6…`). A new client build
changes the header and the list; re-run `tools/wasm_imports.py` and
`tools/gen_stubs.py` before trusting these numbers.

The pinned header used to leave **110** imports as generated stubs. They now
have definitions in `src/`, and `tools/gen_stubs.py` regenerates **0** stubs
for this header.

| Group | Count | File |
| --- | ---: | --- |
| WebGPU (`wgpu*`, `emwgpu*`) | 57 | `src/webgpu_imports.c` |
| Text input | 12 | `src/text_input.c` |
| WebSocket | 9 | `src/websocket.c` |
| Time / timezone | 4 | `src/time_js.c` |
| Assorted runtime | 28 | `src/misc_imports.c`, `src/imports.c` |

The two remaining GPU-named hooks, `emscripten_webgpu_get_device` and
`getWebGpuTimestampInterval`, are scalar and live in `src/misc_imports.c` (no
device / default interval 4).

`tools/implemented.txt` is the authoritative skip list; CMake appends the
feature groups (OPFS, HTTP, fibers) when those backends are built. A new import
that is not listed still gets a generated stub that traps and names itself.

## Time and timezone

`src/time_js.c` implements the four musl shims against the pinned loader:

- `_gmtime_js` writes the eight `tm` fields (seconds through `yday`) and
  returns 1 when the time is not representable.
- `_localtime_js` writes those eight plus `isdst` and `gmtoff` at offset 36.
- `_mktime_js` reads all nine fields, normalises with `mktime()`, writes the
  normalised fields back and returns seconds.
- `_tzset_js` writes the standard offset in seconds west of UTC, the daylight
  flag, and two `UTC±HHMM` names. Names are copied into the caller's buffer and
  the two pointers are written to the `tzname` array, matching the loader.

The code is C11 plus `_WIN32` shims (`gmtime_s`/`localtime_s`, `_mkgmtime64`,
`_tzset`, `_timezone`/`_daylight`); no POSIX-only call is used on Windows.

## Text input

`src/text_input.c` keeps the same observable state as the DOM overlay: current
text, byte selection, multiline/password mode, focus, rect, colour, alignment
and overlay flag. Focus starts SDL text input and blur stops it;
`SDL_EVENT_TEXT_INPUT` fills the pending buffer that `copy_pending_text()` reads,
which is where composition/IME text arrives.

There is no native DOM element, so this layer does **not** draw the input box,
load fonts, or render a caret. The engine still owns editing and calls
`sync_text_and_pos()` after each edit; the imports keep that state in sync for
the engine's next read.

## WebSocket

`src/websocket.c` implements the nine `emscripten_websocket_*` hooks on
libcurl's WebSocket API (`curl_ws_send` / `curl_ws_recv`, libcurl >= 7.86).
libcurl owns TCP, TLS and RFC 6455 framing, so the same file builds on Linux,
macOS and Windows.

- The HTTP upgrade runs on a `CURLM` multi handle from the host frame pump, so a
  slow server does not block the main loop.
- Text is delivered with the trailing NUL the loader includes; binary frames are
  delivered with their exact length. Fragmented messages are reassembled and
  ping frames are answered with pong.
- Callbacks are invoked through the engine's exported indirect function table
  with the loader's event layout: message `{payload, length, is_text}`, close
  `{wasClean, code, reason}`.
- If libcurl is missing or older than 7.86, `emscripten_websocket_new` returns
  `-1`, which is the loader's "WebSocket unavailable" result. The host does not
  pretend the feature works.

## Assorted runtime

`src/misc_imports.c` covers the remainder. The behaviour-bearing ones are:

- `emscripten_outn` / `emscripten_errn` write the guest byte range to
  stdout/stderr; `_emscripten_log_formatted` writes the format string.
- `js_linking_open_url` accepts only `http(s)` and uses `SDL_OpenURL`; it
  returns 1 when the URL was opened and 0 otherwise.
- `js_external_content_sharing_deliver` copies the text to the SDL clipboard.
- `fd_pread` walks the WASI iovec array with `pread` (POSIX) or
  `_lseeki64`/`_read` (Windows) and writes the byte count.
- `_abort_js` and `__assert_fail` abort after printing the assertion.

The stack-snapshot, `pc_get_function`, `msync`, keepalive, strongref and
main-thread-receive hooks are intentionally no-ops: the browser versions either
do nothing on this runtime path or require JS state the native host does not
have.

## GL / WebGL

All 103 `gl*` imports in the pinned header are defined in `src/gl.c`. Every
guest pointer goes through `guest_ptr()`/`guest_str()` before the driver sees
it.

The first wrapper set forwarded the raw `u32` for the five `glGenBuffers`,
`glGenFramebuffers`, `glGenRenderbuffers`, `glGenTextures` and
`glGenVertexArrays` calls. Native GL writes through that number, so the first
`glGenVertexArrays(1, …)` segfaulted in `libgallium`; wasm2c's SIGSEGV handler
mislabelled it as `Call stack exhausted`. They now use
`guest_ptr(a2, n * 4)`.

`glGetString`/`glGetIntegerv` are served from a host cache built once in
`gl_init` (main thread): 16,384 for `GL_MAX_TEXTURE_SIZE`, two ints for
`GL_MAX_VIEWPORT_DIMS`, the space-separated `glGetStringi` list for
`GL_EXTENSIONS` (ES3 returns NULL from `glGetString`), and the native
`OpenGL ES 3.2 …` version string. Mesa's stack probe crashes when those
queries run on a minicoro fibre, so the cache is not an optimisation.

Measured after the fix with the live `Intel` renderer: 787 draws / 487 clears
in 20 s, `draw_fbo=0`, viewport `0,0,1280,699`, 0 missing GL entry points.
The old hardcoded `llvmpipe` host info measured 1,906 draws / 1,106 clears in
15 s; counts vary with the render state, but both execute GL.

## WebGPU

The 57 `wgpu*`/`emwgpu*` wrappers forward their raw wasm arguments to
`webgpu_dispatch()`; the two scalar hooks noted above answer directly. Without
Dawn compiled in, each dispatch call logs once and returns 0; with Dawn the
facade executes the calls it recognises (instance/device creation,
buffer/texture/shader/encoder creation, queue submit, releases).

**Known gap:** the browser implementation keys every object by a JS handle
allocated by the loader. The native facade has no handle table yet, so it cannot
translate every descriptor or object for the remaining entry points. Those log
once and return 0. This is partial Dawn coverage, not full WebGPU parity.

### Handles, not pointers

`WGPUBuffer` and the other WebGPU objects are 32-bit IDs, not JS pointers. The
table belongs to the host; the wasm only carries the index. The browser
implementation in emdawnwebgpu stores the created object pointer as the key in
`library_webgpu.js`'s object table; wasmerio/webgpu uses
`(generation << 24) | (index + 1)` with zero for null and a type tag per slot;
`native-dawn` exposes `register(pointer, object)` / `forget(pointer)` to a
program built against emdawnwebgpu; and Emscripten's
`WebGPU.importJsTexture(obj)` puts the object in the wasm table and returns its
ID.

In C that is one array of `{ void* object; uint32_t type; uint32_t generation;
}`, handle `index + 1`, and a lookup that checks both tag and generation.
`src/webgpu.c` still casts real Dawn pointers with `(u32)(uintptr_t)`, so it
only serves the calls it recognises. The table is the missing piece; it cannot
be exercised until a Dawn library is linked (`WEBLOX_DAWN_LIBRARY`).

## Cross-platform notes

- Time: C11 + `_WIN32` shims; no `clock_gettime`/`timegm` dependency.
- Text: SDL3 only for `StartTextInput`/`StopTextInput`; the state machine itself
  is plain C.
- WebSocket: libcurl, not Winsock/POSIX sockets.
- Assorted: SDL3 for URL/clipboard; `_WIN32` branch for file reads.
- GPU: Dawn is optional and already has a Windows/X11/Metal surface path in
  `src/webgpu.c`.

## Verification

```sh
cmake -S . -B build-static
cmake --build build-static --target weblox
ctest --test-dir build-static
```

The configure line reports `generated 0 import stubs` for the pinned header.
The smoke test instantiates the engine and prints `SMOKE_OK`; it does not
exercise every import's runtime behaviour.
