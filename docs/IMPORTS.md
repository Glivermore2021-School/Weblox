# Import surface

**Build scope:** the `1ef` numbers below were measured against
`version-1ef59424f70d4932` (`WC.h` SHA-256 `d44188d6…`); the 0.749 section at
the end was measured against `WC.h` 290,078 B / `5f58ea91…`. A new client build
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
`getWebGpuTimestampInterval`, are scalar and live in `src/misc_imports.c`.
`emscripten_webgpu_get_device` returns the host object-table handle for the
Dawn device created by `webgpu_init()` (`webgpu_device_handle()`), or 0 when no
device exists; the interval hook returns the loader default 4.

`tools/implemented.txt` is the authoritative skip list; CMake appends the
feature groups (OPFS, HTTP, fibers) when those backends are built. A new import
that is not listed still gets a generated stub that traps and names itself.

## 0.749

Measured 2026-12-02 on the 0.749 header (290,078 B, SHA-256 `5f58ea91…`):
**342 `env` imports + 6 WASI imports = 348**, `tools/gen_stubs.py` emits **0**.
The five imports new in this client are implemented, not stubbed:

| Import | Behaviour (from `WebClient.js`) |
| --- | --- |
| `__asyncjs__rbx_opfs_category_list` | one category: `u64` total bytes, `u32` file count, and a newline-joined `category/file` listing when `with_paths` is set |
| `__asyncjs__rbx_opfs_delete_old_cache` | recursive remove of the pre-category `rbx-storage` container; missing counts as success |
| `clear_crash_attribute` | deletes one key from the crash-attribute table |
| `emscripten_get_visibility_status` | `1` while the window is visible, `0` when minimized or hidden |
| `emscripten_set_visibilitychange_callback_on_thread` | registers the callback and fires it on SDL minimize/hide/restore/show |

`rbx_opfs_list` / `list_sized` were previously hardcoded to an empty cache.
They now enumerate `<opfs root>/<category>/<file>`, skip zero-byte files, sum
sizes and return the joined listing, which is what the loader does. Category
directories are the host's equivalent of the browser's
`rbx-storage-<category>` directories; `rbx_opfs_clear` removes them
recursively.

Symbol coverage is not semantic coverage, but the WebGPU group is now
frame-proven on this host: measured 2026-12-05, place 1818 on the 0.749 engine
rendered a visible Crossroads frame on WebGPU (166 shader modules, 42
pipelines, 12,204 draws, 103 presents; readback `nonblack=954834/954834`).
Since 2026-12-06 the host defaults to WebGPU when Dawn is linked and keeps the
loader's `FFlagWasmPreferWebGPU=False` GL path only for a no-Dawn build;
`WC_SETTINGS` still overrides it. See
[`RENDERING.md`](RENDERING.md#webgpu-renders-a-visible-frame-2026-12-05).

### The 0.749 import implementations live in `WebClient.js`

Measured 2026-12-03: `WebClient.js` under the 0.749 engine base
(`https://setup.rbxcdn.com/webclient/version-aef21dbbee1e453e-RobloxWebClient/`)
is **HTTP 200, 171,077 B**, SHA-256
`c09b2ddb0466f5945c9ef6fac72637443b79a0629c43d53ceb12d334166c3462` — the same
file the 2026-12-02 live-beta row recorded. `WasmPlayer.js` in the same folder
(`mirror/files/WasmPlayer.js`, 43,618 B) loads it with a plain `<script>` tag and
passes one object as both import namespaces:

    var e = { env: We, wasi_snapshot_preview1: We };

so every import implementation for this client is a property of `We` in that one
file. Measured on that file: `We` has **350 entries**, and they decompose
exactly as **342 `env` functions + 6 WASI functions + `memory` +
`emscripten_has_asyncify`**. The 0.749 `WC.h` has 344 unique `w2c_env_*` names:
**342 function imports**, the `w2c_env_memory` accessor, and the
`w2c_env_instance` struct field. The earlier "one declared name" question is
therefore answered: the 343rd declared function is `w2c_env_memory`, which
corresponds to the `memory` import, not to a function import. The six WASI names
are `clock_time_get`, `environ_get`, `environ_sizes_get`, `fd_pread`,
`proc_exit`, `random_get`; `emscripten_has_asyncify` is JS glue rather than a
wasm import.

**0 values are inline bodies**: each is the name of a function defined in the
same file, so "the JS implementation of import X" is a mechanical lookup, not a
guess. Resolution still needs aliases: **106 of the 350 values** are a
`var alias = realFunction` chain (for example `var ec = ve;`), so a lookup that
only searches `function <name>(` misses them. The `1ef` file (`WebClient.js`,
165,774 B) measures the same way: 343 entries, 336/336 header names, the same 7
extras.

Measured body sizes on the 0.749 pair: **74,564 B** of JS across the 350
entries, median **110 B**, **46** bodies at least 400 B, largest **10,406 B**
(`rbx_wasm_rna_connect_js`). On the C side, **327** imports have a hand-written
definition, **21** callback setters are generated by three macros (15
`WIN_REGISTER`, 2 `WIN_REGISTER_GAMEPAD`, 4 `WS_SETTER`), `memory` is the
accessor, and `emscripten_has_asyncify` needs no C function. That is 0 stubs,
and every one of the 350 entries is accounted for.

### What the audit does and does not prove

`tools/gen_stubs.py` proves **symbol coverage**: every import the module declares
has a definition. It does not compare behaviour, so "0 stubs" says nothing about
whether the C does what the JS does. `tools/import_map.py <WebClient.js>
<WC.h>` now emits the reusable mapping: one row per `env` import (name, the
resolved JS body and size, the C definition file/line and body size), plus the
JS bodies at least `--min` bytes. Against the pinned 0.749 pair it maps
**342/342** `env` functions with **0** unresolved JS values and **0** missing C
definitions; the full table and the 67 bodies at least 250 B are in
[IMPORT-MAP.md](IMPORT-MAP.md).

Byte size is not a fidelity metric — C is much denser than minified JS — but a
large JS body with a tiny C body is a reason to read both. Measured on the 0.749
pair: `rbx_opfs_install_helpers` 1,839 B JS / **43** B C,
`wgpuCommandEncoderBeginRenderPass` 1,201 / **149**,
`wgpuDeviceCreateBindGroupLayout` 1,044 / **147**, `wgpuSurfaceConfigure` 618 /
**124**. Those are candidates, not findings; whether the C is faithful is
decided by reading the two bodies.

One deviation is already documented: `emscripten_websocket_new` returns `-1` when
libcurl is missing or older than 7.86, which is the loader's "WebSocket
unavailable" value. That is faithful to the failure path and unfaithful to the
success path until libcurl can be assumed.

### Pointer-source tracking: one real divergence

Reading the 46 bodies at least 400 B found an import that returned a false
value, not merely a simplified one:

| Import | JS (`WebClient.js`) | C before 2026-12-03 |
| --- | --- | --- |
| `install_pointer_source_tracking` | sets `lastPointerType = "mouse"`, adds eight `pointer*` listeners plus `touchstart`, and tracks `penContactActive` / `penFiresTouchEvents` | empty body |
| `is_mouse_sourced_event` | `false` only for touch; for pen, `penFiresTouchEvents === false` after the contact rules | returned `0` for every call |

On a desktop the JS returns true for every mouse event, while the C returned
false; the engine therefore saw no mouse-sourced events. Fixed by tracking SDL
mouse, finger and pen events in `src/window_sdl.c` and keeping the JS state in
`src/host_info.c` (`weblox_pointer_source_*`). `install_pointer_source_tracking`
now resets that state, which is what the JS install does. `is_touch_screen_device`
now asks `SDL_GetTouchDevices` instead of returning `0`, matching
`navigator.maxTouchPoints > 0`. The fix builds (`cmake --build build-749
--target weblox`). A 200-turn smoke with the WebGPU settings reached `join:
initialized dm` but drew 0; a 1500-turn run with `wc-settings-749.json` exited 0
with `[gl] draws=6298 clears=3081` at viewport `0,0,1366,699`. No live mouse/pen
measurement exists yet.

Other large-body candidates read so far, and why the byte ratio is not a gap:

- `rbx_opfs_install_helpers` (1,839 B JS / 43 B C): the JS installs globals that
  the other OPFS imports consume; the C host has static helpers (`opfs_path`,
  `list_files`, `load`) and never reads those globals.
- `rbx_opfs_open` (457 / 51): the JS caches a `SyncAccessHandle` for later reads;
  C `rbx_opfs_read_sync_if_cached` loads the file per call, so the handle cache
  is not on its read path.
- `schedule_main_loop` (451 / 114): C keeps the turn flag set because the native
  pump already turns every frame; the JS MessageChannel schedules the same
  `main_loop_iteration`.
- The WebGPU wrappers (`wgpuCommandEncoderBeginRenderPass` 1,201 / 149 and the
  rest) are thin `webgpu_dispatch` forwards; the wasm32 decoding lives in
  `src/webgpu.c`, so the wrapper size is not the comparison.

`js_external_content_sharing_deliver` copies the text to the SDL clipboard and
ignores the `share` flag; there is no native share prompt. That is a deliberate
reduction (the browser UI cannot exist), not a silent stub.

### Functional comparison (2026-12-04)

Reading the resolved bodies, not just their sizes, found one wrong value and a
small set of reductions. Everything else reviewed is either a thin forward to an
equivalent native API or a browser-UI path the engine does not need here.

| Import | JS | C | Verdict |
| --- | --- | --- | --- |
| `emscripten_get_now`, `clock_time_get` (clocks 1-3) | `performance.timeOrigin + performance.now()`: epoch milliseconds | elapsed milliseconds since host start (clocks 1-3 added 1000 ms) | **wrong value, fixed 2026-12-04**: C now returns epoch ms and clock 1-3 the same instant in ns |
| `_emscripten_receive_on_main_thread_js` | awaits the closure's promise and reports through `_emscripten_run_js_on_main_thread_done` | calls that completion inline with the synchronous result | an async closure would complete too early; never exercised in the measured runs |
| `emscripten_asm_const_int_sync_on_main_thread` | suspends the worker (JSPI) until main runs the closure | blocks the worker on a semaphore (20 s cap) while main drains the queue | same ordering, different suspension mechanism |
| `js_linking_open_url` | returns `2` when it shows the "open in a new tab" prompt | returns only `0`/`1`, `SDL_OpenURL` | no DOM prompt exists; the engine only treats nonzero as success |
| `setup_font` | loads a `FontFace` into `document.fonts` | stores family/weight/size/italic for the native text state | the engine renders its own text; the DOM font is only for the browser input overlay |
| `glBindBuffer`, `glGetProgramiv`, `glGetShaderiv`, `glDrawElements` | maintains a WebGL object-name map and computes `*_MAX_LENGTH` from active uniforms | forwards to native GL/GLES | equivalent on native GL, where those enums and real names exist; no browser name map needed |
| `schedule_main_loop` | MessageChannel loop with a 1 ms floor | host pump turns every frame | documented reduction, same turn source |
| `rbx_opfs_*` | caches `SyncAccessHandle`s and async directory handles | opens/reads the file per call | same observable listing/read/write results; different caching |

The byte-size table is only an ordering for that reading. A small C body is not
a proof of parity, and the rows marked "not exercised" are exactly that: no
measured run has called them with an asynchronous closure.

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
and overlay flag. Focus starts SDL text input and blur stops it.
`SDL_EVENT_TEXT_EDITING` inserts the IME pre-edit at the selection and
`SDL_EVENT_TEXT_INPUT` replaces it with the committed text; the shadow value is
published through `on_virtual_text_changed(byte_len, sel_start, sel_end)` and
`copy_pending_text()` returns the whole value, like WebKeyboard's
`pendingBytes`.

There is no native DOM element, so this layer does **not** draw the input box,
load fonts, or render a caret. In the browser the `<input>`/`<textarea>` owns
editing and the engine syncs after each DOM edit; the host performs those edits
(Backspace, Delete, arrows, Home/End, selection) on the shadow value. The
engine's `sync_text_and_pos()` carries the caret and selection end in UTF-8
byte offsets and is applied back to the shadow.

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

Texture uploads had a second pointer bug. When `GL_PIXEL_UNPACK_BUFFER` is
bound, `glTexImage2D`/`glTexSubImage2D` interpret their last argument as a
**byte offset into the PBO**, not a client pointer. The engine uploads at least
some textures that way. `tex_upload_data()` translates the guest pointer to the
PBO offset (and still handles unbound uploads directly); eight texture entry
points use it as of 2026-12-04. Whether the textures themselves are correct is
not yet observable, because the game DataModel never arrives (see
[JOIN.md](JOIN.md#webtransport-connects-but-no-datamodel-measured-2026-12-04)).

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
`webgpu_dispatch()`, which owns the object table and the guest-struct decoding.
Without a WebGPU library linked, each call logs once and returns 0.

### Handles are table indices, with two allocation rules

The 0.749 loader inlines emdawnwebgpu's glue, so the table semantics are
recorded there rather than inferred. Every object lives in a dense JS array
(`Internals.jsObjects`); the imports split into two families:

| Import shape | Who chooses the slot | 0.749 example |
| --- | --- | --- |
| `emwgpuDeviceCreateBuffer(device, desc, handle)` -> bool | **the engine** passes the handle; the host stores the object at that slot | `emwgpuDeviceCreateBuffer`, `emwgpuDeviceCreateShaderModule` |
| `wgpuDeviceCreateTexture(device, desc)` -> handle | the host allocates the next free slot and returns it | `wgpuDeviceCreateTexture`, `wgpuDeviceCreateBindGroup` |

`src/webgpu.c` mirrors that: `gpu_put(object, want)` uses `want` when the
engine supplied one and scans for a free slot otherwise; `gpu_get(handle)`
resolves both families. Returning a raw host pointer cast to `u32` would be
wrong — the engine reuses small integer slots.

### Guest structs are wasm32, native structs are not

The guest was compiled against emdawnwebgpu's `webgpu.h`: pointers are 32-bit,
labels are `WGPUStringView {ptr,len}` at offset 4, and `u64` fields are
8-byte aligned. They cannot be memcpy'd into native structs (64-bit pointers),
so each descriptor is decoded field by field. The offsets come from the loader
bodies, for example:

| Struct | Fields used |
| --- | --- |
| `WGPUBufferDescriptor` (40 B) | usage u64 @16, size u64 @24, mappedAtCreation @32 |
| `WGPUTextureDescriptor` | usage @16, dimension @24, size @28, format @40, mips @44, samples @48, viewFormats @52/56 |
| `WGPUSamplerDescriptor` | address modes @12/16/20, filters @24/28/32, lod @36/40, compare @44, anisotropy @48 |
| bind-group-layout entry (88 B) | binding @4, visibility @8, buffer @24, sampler @48, texture @56, storage @72 |
| bind-group entry (40 B) | binding @4, buffer @8, offset @16, size @24, sampler @32, view @36 |
| colour attachment (56 B) | view @4, depthSlice @8, resolve @12, load @16, store @20, clear f64x4 @24 |

### Measured backend status

Compiled and linked on Linux x64 against **wgpu-native v29.0.1.1**
(`webgpu-linux-x86_64-release.zip`, 15,962,605 B): `src/webgpu.c` builds with
`WEBLOX_HAVE_DAWN=1` against its `webgpu.h`, `weblox_window_init` links, and
`webgpu_init()` prints `WebGPU instance/adapter/device ready`. Adapter and
device creation therefore work against a real implementation.

Surface creation panics inside wgpu-native's GLES backend
(`wgpu-hal-29.0.3/src/gles/egl.rs:188: BadAccess`) because SDL owns the
process's EGL context; moving `webgpu_init()` before `weblox_window_init()` let
the adapter/device succeed but not the surface, and `WGPU_BACKEND=vulkan` did
not change the chosen backend.

Dawn's Vulkan backend does not share that limitation. Measured 2026-12-02 with
the `native-dawn` v0.1.6 Linux x64 prebuilt (Dawn commit
`1e975e28f98a0285e44150a7f64b3bb89f27c719`): `webgpu_init()` reports
`WebGPU instance/adapter/device ready (handle=1)`, `webgpu_create_surface()`
reports `surface created`, and the run exits 0. The engine reaches
`launchUGCGame` and `initialize` returns 0, but it still draws nothing:
`[gl] draws=0 clears=0 last_fbo=0 draw_fbo=0`; `emscripten_webgpu_get_device`
was not called, so no pipeline or mapped buffer was exercised. At that point
this was a device-initialisation gap above the host facade, not a missing
import or a Dawn surface failure. The old `Mode 4 failed` result is gone with
the prebuilt. **Superseded 2026-12-05:** the 0.749 host does reach a WebGPU
draw and a visible frame (see
[`RENDERING.md`](RENDERING.md#webgpu-renders-a-visible-frame-2026-12-05));
the default settings still select GL.

### Pipeline and buffer-mapping layouts

`src/webgpu.c` now decodes the nested pipeline descriptors from the loader's
`makeRenderPipelineDesc` / `makeComputePipelineDesc` and buffers from `xc` /
`yc`. Key wasm32 offsets (from the loader bodies, not a guess):

| Guest struct | Fields used |
| --- | --- |
| render pipeline (96 B) | layout @12, vertex @16 (module @4, entryPoint @8, constants @16/20, buffers @24/28), primitive @48 (topology @4, strip @8, front @12, cull @16, unclipped @20), depthStencil ptr @72, multisample @76 (count @4, mask @8, alpha @12), fragment ptr @92 |
| vertex buffer layout (24 B) | stepMode @4, arrayStride u64 @8, attributeCount @16, attributes ptr @20 |
| vertex attribute (24 B) | format @4, offset u64 @8, shaderLocation @16 |
| colour target (24 B) | format @4, blend ptr @8, writeMask @16 |
| blend state (24 B) | colour component @0, alpha component @12; each component is operation/src/dst at @0/4/8 |
| depth-stencil (68 B) | format @4, depthWriteEnabled @8, depthCompare @12, stencilFront @16, stencilBack @32, readMask @48, writeMask @52, depthBias @56, slope @60, clamp @64 |
| compute pipeline (40 B) | layout @12, compute @16 (module @4, entryPoint @8, constants @16/20) |
| constant entry (24 B) | key StringView @4, value f64 @16 |

`emwgpuBufferMapAsync(buffer, futureId, mode, offset, size)` maps through
`wgpuBufferMapAsync` and calls
`emwgpuOnMapAsyncCompleted(instance, futureId, status, 0)`; success is the
Dawn/WebGPU value 1, and `size == 0xffffffff` maps to `WGPU_WHOLE_MAP_SIZE`.
`emwgpuBufferGetConstMappedRange` copies the mapped range into
`w2c_WebClient_malloc` and tracks it per buffer; `BufferUnmap` frees those
guest copies and unmaps, matching the loader's `bufferOnUnmaps`.

So the descriptor surface is implemented and, as of 2026-12-05, frame-proven:
`FFlagWasmPreferWebGPU=True` with the prebuilt Dawn library renders a visible
Crossroads frame (166 shader modules, 42 pipelines, 103 presents). The default
settings still keep `False` (GL path); `WC_SETTINGS` selects WebGPU. See
[`RENDERING.md`](RENDERING.md#webgpu-renders-a-visible-frame-2026-12-05).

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

## Import coverage (measured 2026-12-03)

`WEBLOX_IMPORT_COVERAGE=1` prints `[imp ] <name>` the first time the engine
calls an implemented import (a static bitmap in `src/abort_debug.c`). A 300-turn
run with the prejoin join data and the 0.749 settings blob reached **52**
imports. It never called:

- `rbx_wasm_rna_connect_js` (the WebTransport start)
- `js_web_client_start_webtransport_probe`,
  `js_web_client_take_webtransport_probe_result`
- `js_web_client_ms_since_navigation`
- `js_fetch_file`, `emscripten_start_fetch`, `emscripten_fetch` and every
  other `…_fetch_*`
- any join-related `read_host_info_*` key

It did call `emscripten_websocket_new` plus its callback setters and
send/close, the `js_keyboard_layout_*` group, and the UI/audio/GPU imports.
On this host the engine's only network attempt is the SignalR websocket, which
fails with error 22 because the `userhub` URL is built with an empty id. That
empty id is **not fatal by itself**: a joined browser client opened the same
URL with an empty `id` too (see
[the joined client](#a-joined-browser-client-135-of-330-imports-no-connect_js)).

Re-run with `WEBLOX_IMPORT_COVERAGE=1` after any import change: the list is
the cheapest way to see which host functions a real client build actually
needs.

## A joined browser client: 135 of 330 imports, no `connect_js`

Added 2026-12-03, measured with `tools/cdp_join.py` against the live page on a
successful join (place 1818, Chrome 158.0.8127.88, WebGPU device,
`[WasmPlayer] Engine channel set to "production"`, title "Crossroads"). The
page ran `version-aef21dbbee1e453e` (0.749), the pin in `deps/pins.env`, and
loaded `WebClient.js` from that base (171,077 B, `c09b2ddb…`). The JS read as
the oracle for these names is the same generation, `.cache/js-749/`
(`WasmPlayer.js` 43,618 B, `9bb9474d…`); `.cache/js/` is an older pair
(165,774 B / 38,371 B) of unknown client version.
`WebAssembly.instantiate` started at 2,607 ms of page time. The loader passes
one object as both namespaces (`{env: We, wasi_snapshot_preview1: We}`), so the
harness wraps each name twice: **330 unique names / 660 entries, 135 called**.

| Import | Calls |
| --- | --- |
| `clock_time_get` | 2,201,536 |
| `emscripten_get_now` | 1,956,688 |
| `wgpuRenderPassEncoderSetBindGroup` | 1,157,748 |
| `emscripten_sample_gamepad_data` | 1,084,932 |
| `wgpuRenderPassEncoderDrawIndexed` | 565,984 |
| `wgpuRenderPassEncoderSetStencilReference` | 321,256 |
| `wgpuRenderPassEncoderSetVertexBuffer` | 249,554 |
| `wgpuRenderPassEncoderSetPipeline` | 233,364 |
| `wgpuQueueWriteBuffer` | 155,324 |
| `wgpuBufferGetSize` | 132,444 |
| `wgpuRenderPassEncoderDraw` | 51,434 |
| `wgpuCommandEncoderBeginRenderPass`, `wgpuRenderPassEncoderEnd` | 46,490 each |

The page fetched `shaders/shaders_webgpu.pack` at 60,242 ms, so this is the
WebGPU shader path, not `shaders_glsles3_web.pack`.

**After the join, `rbx_wasm_rna_connect_js` is called 0 times**, as are
`js_web_client_start_webtransport_probe` and
`js_web_client_take_webtransport_probe_result`; `emscripten_start_fetch` is 0.
`emscripten_websocket_new` is called **4** times, and the page realm created
two `wss://realtime-signalr.roblox.com/userhub/?id=` sockets (5,740 ms and
61,385 ms), **both with an empty `id`**, and no `WebTransport` at all
(`wt: []` in the page realm). So the empty id and the unused `connect_js` are
both compatible with a successful join in the real client: neither is the join
starter.

What this does **not** measure: the 47 `fetch()` calls are page-realm only
(`guac-v2/v1/bundles/cookie-policy`, `WebClient.fsindex.txt`,
`InExperiencePatchConfig`, `InExperience.rbxm`, fonts,
`shaders/shaders_webgpu.pack`); none is `gamejoin`, because the engine's own
HTTP is issued from an `em-pthread` worker realm — the Network domain on that
worker session records `POST https://gamejoin.roblox.com/v1/join-game` (200,
9,914 B) — and the `stub.js` worker is a separate realm whose record was not
dumped. Export call counts are unmeasured: all 85 exports are
non-configurable (`Cannot redefine property: __wasm_call_ctors`, `malloc`,
`free`, `main_loop_iteration`, …), and those refusals are the run's whole
`errors` list, not engine faults. The traced 2026-12-03 run has 66 page
`fetch()` calls and 660 import keys / 266 called.
