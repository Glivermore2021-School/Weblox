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

Symbol coverage is not semantic coverage. The WebGPU group now has the
loader's object table, wasm32 struct decoding, render/compute pipeline
construction and buffer mapping, but a live WebGPU frame is still unmeasured
(the engine reports `WebGPU browser device was not initialized`), so the
renderer preference stays `FFlagWasmPreferWebGPU=False` (GL path). Do not read
"0 stubs" as "WebGPU works".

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
reports `surface created`, the run exits 0, and the window process is not
aborted. The engine still logs `Mode 4 failed: WebGPU browser device was not
initialized`; `emscripten_webgpu_get_device` was not called in that run, so no
pipeline or mapped buffer was exercised. This is a device-initialisation gap
above the host facade, not a missing import or a Dawn surface failure.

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

So the descriptor surface is implemented, but WebGPU is **not yet
frame-proven**: the engine's pre-initialized-device path has not run, and
`FFlagWasmPreferWebGPU` stays `False`; the GL path is the one that draws.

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
