# Rendering: WebGPU first, GL as a fallback

The engine has two renderer backends and picks one at start-up from
`applicationSettings.FFlagWasmPreferWebGPU`. This host has code for both, one
of them has run real GL calls, and neither has produced a visible frame. The
decision below is about **order**, not about dropping one.

## The two paths

| Path | Host code | Engine side | Selected by |
| --- | --- | --- | --- |
| GL ES 3 | `src/gl.c`, 1,317 lines, 103 `w2c_env_gl*` definitions | `gl*` imports, `shaders_glsles3_web.pack` | `FFlagWasmPreferWebGPU=False` |
| WebGPU | `src/webgpu.c`, 1,480 lines, 57 `wgpu*`/`emwgpu*` names through `webgpu_dispatch()` | `wgpu*` imports, WGSL pipelines | `FFlagWasmPreferWebGPU=True` |

`WasmPlayer.js` (`38,371 B`, SHA-256 `6e4ae863…`) reads
`?renderer=webgpu|webgl` behind `WebClientRenderQueryParams` and writes the
flag; the `/v2/settings/application/WebClientApp` blob for 0.749 already
carries **`FFlagWasmPreferWebGPU=True`**, so a real 0.749 client prefers
WebGPU. `src/prepare.c` forces `"False"` on this host until a WebGPU draw is
measured — the GL path is therefore a **host-side deviation**, not the shape
the client uses.

## What is measured today

**GL runs real calls and still shows nothing.** A 20-second run on this box
records **787 `glDraw*` and 487 `glClear*`** calls, 0 missing entry points,
`draw_fbo=0` and viewport `0,0,1280,699` (an earlier run measured 1,906 draws
and 1,106 clears in 15 s; the count is render-state dependent). The window
stays black.

**The draws reach the drawable, and they are black.** Measured 2026-12-03 on
`build-749`: 1,500 turns made 8,497 draws and 4,391 clears. Every sampled
draw logged `ctx=1` with the same thread id as the GL context owner, and the
last draw targeted `FBO 0`. Five `glReadPixels` captures at turns 250, 500,
750, 1000 and 1250 (viewport 1366x699) returned `(0,0,0)` for every one of
the 954,834 pixels. That closes the thread-affinity question: the black frame
is the engine's own output, not a draw that missed the context.

Re-confirmed 2026-12-03 with `wc-settings-749.json`: 1,500 turns made 5,480
draws and 2,910 clears; PPM captures at turns 500 and 1000 were 1366x699,
every byte zero, and byte-identical. The draw count varies with render state
(5,480 here, 6,298 without capture, 8,497 in the earlier run); the captured
frame does not.

**The loading GUI is page DOM, not engine output.** `WasmPlayer.js` looks up
`loading-overlay`, `loading-background-image`, `loading-experience-title`,
`loading-experience-creator`, `status` and the `.loading-error-panel` elements
and drives them from page markup and CSS. The engine's canvas is the black
surface underneath. A native SDL window therefore cannot show that overlay; it
would need the browser page. Capture switches for this check:
`WEBLOX_CAPTURE_PPM=<prefix>` and `WEBLOX_CAPTURE_EVERY=<turns>`.

**WebGPU is initialised but never used by the engine.** With the `native-dawn`
v0.1.6 prebuilt, `webgpu_init()` and `webgpu_create_surface()` succeed, the
engine reaches `launchUGCGame` and `initialize` returns 0, `first_frame_ms=3`,
but `[gl] draws=0` and the `emscripten_webgpu_get_device` import is never
called. The GL counters are zero on that run because the engine took the
WebGPU branch.

**The Deno client proves WebGPU can join, not that GL works.** Its log shows
`joinGameSucceeded` and a real `1818 - Alcohol` window at 1280x699, with the
latest engine (`version-aef21dbbee1e453e`, 0.749). Its
`page/gl.ts` is headed **"Shape-only WebGL2"**: hardcoded
`drawingBufferWidth: 1280`, `drawingBufferHeight: 720`,
`checkFramebufferStatus` always `0x8cd5`, `readPixels` filling zeros. It is a
lookalike that keeps the engine from seeing a missing API; it proves nothing
about real GL.

## The page picks WebGPU and throws without an adapter

Measured 2026-12-03 on Chrome 158.0.8127.88 and Mesa 25.0.7 (Intel UHD 620 and
llvmpipe). `WasmPlayer.js` chooses the renderer with
`W = k.renderer !== void 0 ? k.renderer === "webgpu" : Ut()` (`Ut` is
`WasmPreferWebGPU`) and creates a device only on that branch,
`let A = W ? await st() : void 0`. `st()` throws on every failure — no
`navigator.gpu`, `requestAdapter()` null, or no `texture-compression-bc`/`-etc2`
— and nothing catches it, so `pt()` never reaches `WebClient.wasm`.

Without Vulkan switches the page logged `[WasmPlayer] Selected WebGPU`,
`[WebGPU] Requesting high-performance adapter` and then
`[WasmPlayer] startup failed: Error: The browser did not provide a WebGPU
adapter.` after `WebClient.wasm.br` (HTTP 200, 23,893,138 B) and 25,085
preloaded flags, and showed "Unable to start Roblox. Check the console and
reload." Chrome's own log warned
`'--ozone-platform=wayland' is not compatible with Vulkan. Consider switching
to '--ozone-platform=x11' or disabling Vulkan`.

With `--enable-unsafe-webgpu --enable-features=Vulkan --disable-vulkan-surface`
the adapter reported `texture-compression-bc`, `-bc-sliced-3d`, `-etc2`, `-astc`,
`texture-formats-tier1`, `rg11b10ufloat-renderable`, `float32-filterable` and
`timestamp-query` all true, and Chrome's own stderr logged
`Selected adapter: Intel(R) UHD Graphics 620 (KBL GT2), arch=gen-9,
vendor=intel, backend=Vulkan, adapterType=Integrated GPU`. The device
initialized with
`core-features-and-limits`, `texture-compression-bc`, `-bc-sliced-3d`, `-etc2`,
`-astc`, `-unaligned`, `texture-formats-tier1`, `rg11b10ufloat-renderable`,
`float32-filterable` and `timestamp-query`. The page then logged
`[WasmPlayer] Engine channel set to "production"`, engine `[wasm-cors]` and
`[DFLog]` lines, opened `wss://realtime-signalr.roblox.com/userhub/?id=`, and
place 1818 rendered in the window. `tools/cdp_join.py` passes the three
switches.

Re-checked 2026-12-03 18:39 after reopening Chrome with the same switches on
`/tmp/weblox-cdp-profile`: a probe on `about:blank` returned
`no navigator.gpu`, and the same probe on an https page returned
`{"vendor":"intel","architecture":"gen-9"}` with `requestDevice()`
succeeding. Probe WebGPU on an https page, not `about:blank`, and leave
`--ozone-platform=x11` out only if the Wayland warning above is acceptable:
it is logged and the page still renders.

The page also accepts `?renderer=webgl` (`at()` parses it): read in the
bundle, not run. It is the page's own escape hatch, not a host decision.

## Decision

1. **WebGPU is the primary renderer.** Finish the join and the first visible
   frame on WebGPU.
2. **GL stays as a documented fallback, added later** behind a single
   `weblox_renderer` choice. It is not a second renderer to develop in
   parallel; it is the same engine with a different import table and present
   path.
3. **No GL work starts before WebGPU draws a frame.** The gate is in
   [When the fallback is added](#when-the-fallback-is-added).

## Why not GL first

The tempting argument is that the GL path already exists: `src/gl.c` dispatches
straight into the driver's GL ES 3, `window_sdl.c` creates a real ES-profile
context, and 787 draws already execute. That looks like less work than a WebGPU
object table.

Three measured facts outweigh it:

- **A GL frame is not what a user gets.** The real 0.749 settings prefer
  WebGPU, so GL-only success would still not match the client. The path we are
  forcing is one we chose.
- **GL is thread-bound and the engine is not.** The context is created and
  made current once, on the main thread, in `window_sdl.c:605-610`. The engine
  runs on minicoro fibers and worker threads (`docs/ARCHITECTURE.md`), and
  `glGetIntegerv`/`glGetString` answered from a fibre already crashed Mesa's
  stack probe. A correct fallback therefore needs every one of the 103 imports
  marshalled onto the context-owning thread, plus the swap moved with it. Dawn
  owns that problem internally; GL hands it to us.
- **GL work cannot validate WebGPU.** The object table, descriptor decoding
  and buffer mapping in `src/webgpu.c` are the part that ships with the
  client. A working GL path would leave that untouched.

Those are reasons for the order, not for deleting `src/gl.c`. The GL code is
what makes the fallback cheap later.

## The Deno client is an oracle, not a dependency

`build/deno-old/` is an out-of-tree extraction of the older Deno client. It is
**not linked, not shipped and not a build input**: no CMake target reads it,
`tools/implemented.txt` does not come from it, and the pinned engine is the
only engine. Keep it that way.

As an oracle it answers questions this host cannot answer alone: which backend
the live client picks, which imports the engine actually calls and in what
order, and what values it expects back (the `rbx_wasm_rna_connect_js`
argument list, the WebGPU device handoff, the join identity). Port the
**behaviour** into `src/`, never the file.

Do not copy `page/gl.ts` or replace host code with it. It reports capabilities
the host does not have, which is exactly the failure mode this repo avoids
elsewhere: a stub that claims success hides the real gap. Licence is moot for
oracle use because nothing is distributed or linked; it becomes a real question
only if the code itself is copied into this repository, and the answer there is
"do not".

## When the fallback is added

All of these must hold first:

1. A WebGPU run draws a visible frame for at least 600 turns
   (`WEBLOX_RUN_TURNS=600`, `WEBLOX_WARMUP_TURNS=60`) on the pinned engine,
   with the frame inspected, not just counted.
2. A target platform without a usable WebGPU adapter is **measured**, with the
   machine, GPU and driver recorded here. "Old hardware" is not a measurement.
3. The GL path is then fixed as a backend, not as a second renderer: imports
   marshalled to the owning thread, present on that thread, and one selection
   point instead of two engine paths.

Until 1 and 2 hold, a GL fallback is unverifiable work. Adding it now would
double the debugging surface while neither path has shown a pixel, and a black
frame would have two possible owners.

## Open questions

- **Do the 787 GL draws reach the default framebuffer?** Answered 2026-12-03:
  yes. A 1,500-turn run logged `ctx=1` for all 8,497 draws on the GL-owner
  thread, the last draw targeted `FBO 0`, and five `glReadPixels` captures were
  100% `(0,0,0)`. The context is not the cause; the engine draws black.
- **Does any target machine lack a WebGPU adapter?** On this box the
  *browser's* adapter needs Chrome's Vulkan switches (see above), while the
  host's pinned Dawn prebuilt created a surface and a device without them.
  Other machines are unmeasured; gate 2 still needs one.
- **Does the engine still render through GL at all in 0.749?** Unmeasured. The
  `draws=0` on the `True` run is the WebGPU branch and says nothing about the
  GL branch.
