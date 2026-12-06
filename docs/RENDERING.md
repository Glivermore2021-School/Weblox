# Rendering: WebGPU first, GL as a fallback

The engine has two renderer backends and picks one at start-up from
`applicationSettings.FFlagWasmPreferWebGPU`. This host has code for both, one
of them has run real GL calls. WebGPU produced the first visible frame on
2026-12-05 (Crossroads, place 1818); GL remains the fallback. The decision
below is about **order**, not about dropping one.

## The two paths

| Path | Host code | Engine side | Selected by |
| --- | --- | --- | --- |
| GL ES 3 | `src/gl.c`, 1,317 lines, 103 `w2c_env_gl*` definitions | `gl*` imports, `shaders_glsles3_web.pack` | `FFlagWasmPreferWebGPU=False` |
| WebGPU | `src/webgpu.c`, 1,610 lines, 57 `wgpu*`/`emwgpu*` names through `webgpu_dispatch()` | `wgpu*` imports, WGSL pipelines | `FFlagWasmPreferWebGPU=True` |

`WasmPlayer.js` (`43,618 B`, SHA-256 `9bb9474d…`) reads
`?renderer=webgpu|webgl` behind `WebClientRenderQueryParams` and writes the
flag; the `/v2/settings/application/WebClientApp` blob for 0.749 already
carries **`FFlagWasmPreferWebGPU=True`**, so a real 0.749 client prefers
WebGPU. As of 2026-12-06 `src/prepare.c` defaults the flag to `"True"` when
`WEBLOX_HAVE_DAWN` is compiled in and keeps `"False"` for a no-Dawn build.
That matches the shipped client instead of the earlier GL-only default.
`WC_SETTINGS` still overrides the flag.

## What is measured today

**GL runs real calls and still shows nothing.** A 20-second run on this box
records **787 `glDraw*` and 487 `glClear*`** calls, 0 missing entry points,
`draw_fbo=0` and viewport `0,0,1280,699` (an earlier run measured 1,906 draws
and 1,106 clears in 15 s; the count is render-state dependent). The window
stays black.

That is why the default no longer selects GL when Dawn is present. A
2026-12-06 default launch still made **279k `[gl] draw#` calls** with no
`webgpu_present` and a black `xwd` capture. With the full live settings and
`FFlagWasmPreferWebGPU=True`, the same client logged
`[gpu] present src=1366x699 surface=1366x699` and the capture showed the
joined Crossroads world, HUD and leaderboard. The complete settings blob was
**1,450,045 B**; a 243-byte blob with
`FFlagUseRbxTransportClient3=True` still logged
`useRbxTransportEnabled=false`, so the small blob is not a join configuration
and the reason is unknown.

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

**WebGPU is used, but stopped before the shader pack (fixed 2026-12-05).**
Corrected 2026-12-04:
with `FFlagWasmPreferWebGPU=True` the engine calls
`emscripten_webgpu_get_device`, creates a device/queue and a 1×1 dummy texture,
logs `RenderView created[1]` and the `[channel] Caps` block, then traps on an
unaligned i64 atomic in the pinned archive's runtime. The earlier “never used”
reading predates the four host fixes recorded below.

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

1. **WebGPU is the primary renderer.** It produced the first visible frame on
   2026-12-05; keep it the shipping path.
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

## Chrome is the only oracle; Deno is retired (2026-12-05)

`build/deno-old/` is an out-of-tree extraction of the older Deno client. It is
**not linked, not shipped and not a build input**, and since 2026-12-05 it is
**not consulted**: it predates the pinned 0.749 client, so it cannot answer
questions about it. Chrome runs the same wasm under V8 and is the oracle —
procedure, outputs and rules of evidence are in
[`ORACLE.md`](ORACLE.md).

Port the **behaviour** into `src/`, never a file. Do not copy `page/gl.ts` or
replace host code with it: it reports capabilities the host does not have,
which is the failure mode this repo avoids everywhere else — a stub that
claims success hides the real gap. Licence is moot for oracle use because
nothing is distributed or linked; it becomes a real question only if the code
is copied into this repository, and the answer there is "do not".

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
- **Does the engine still render through GL at all in 0.749?** Measured
  2026-12-04: yes. The GL branch loads 1,827 shaders, reaches `SceneManager`
  and makes 245 draws in the same joined run; every captured pixel is zero.
  The `draws=0` on the WebGPU runs says nothing about the GL branch.

## WebGPU reaches RenderView, then the old pinned archive trapped (2026-12-04, fixed)

Measured on `build-749`, place 1818, `FFlagWasmPreferWebGPU=True` in the
settings file, `SDL_VIDEODRIVER=x11` on this Wayland session. The surface is
only created from an X11 window handle: with SDL's Wayland driver the engine
logs `SurfaceController: RenderView is NULL` and never starts WebGPU.

The sequence with the four host fixes:

1. `emscripten_webgpu_get_device -> 1`. Before `src/asm_const.c` answered
   closure `9186433` from `webgpu_ready()`, this import was never called and
   the engine logged `Mode 4 failed: WebGPU browser device was not initialized`.
2. `wgpuDeviceHasFeature` for 14, 15, 19, 3, 2, 4, 6, 24, 5, 7 and 12.
   Features 3 (`Depth32FloatStencil8`) and 2 (`DepthClipControl`) read false
   until the device was created with the browser's feature set.
3. `wgpuDeviceGetLimits`, filled with the `WebClient.js` `fillLimitStruct`
   layout: `nextInChain` at 0, u32 limits from 4, u64 at 64/72/96,
   `maxImmediateSize` at 148. The call returns `WGPUStatus_Success` (0).
4. `RenderView created[1]`, the `[channel] Caps` block, and
   `wgpuDeviceCreateTexture` for a 1x1x1 `fmt=22 usage=6` dummy.
5. `[def] main_loop_iteration trapped: Unaligned atomic memory access`. gdb
   puts the trap at `i64_atomic_rmw_add_shared_unchecked -> wasm_rt_trap(9)`.
   This was the state **before** the all-platform O0 rebuild (run 47441818668);
   after relinking against that archive the run continues to the current
   blocker below.

Why it trapped: the then-pinned O0 archive (`914990cc...`, built 2026-12-02 by
run 46934440397) carries `rt-wasm-rt-impl.o`. `CMakeLists.txt` deliberately
does not link `wc_runtime` in prebuilt static mode - the archive is the only
carrier of the WABT runtime - so the archive's unpatched `wasm_rt_trap`
longjmped and the renderer iteration died.

A 2026-12-03 patch made `deps/wabt/wasm-rt-impl.c` return for
`WASM_RT_TRAP_UNALIGNED` instead (a 1,500-turn run had trapped at
`i64.atomic.load` and `i32.atomic.rmw.add`). **That patch was removed on
2026-12-05:** Chrome rejects those accesses, so the engine never performs one
there, and ignoring it here turned a located fault into a delayed Rust panic.
`WASM_RT_TRAP_UNALIGNED` unwinds again. The pinned archives still carry the
old runtime until `build-engine` republishes them; source mode is the faithful
one until then (docs/FINDINGS.md).

**Corrected 2026-12-04:** the first rebuild still aborted. `wasm_rt_trap` was
declared `WASM_RT_NO_RETURN`, so the compiler discarded the patch's `return`;
the object logged `[trap] unaligned atomic ignored` and fell through to
`abort()`. `deps/wabt/wasm-rt.h` now declares it normally. The all-platform rebuild (run 47441818668) carries the header change in all
three O0 archives.  The Linux object returns 0 from `wasm_rt_trap(9)`; the
macOS and Windows objects contain the same patched log and are built from the
same header.  Sizes: Linux 136,928,796 B (`9b769095...`), macOS 139,891,981 B
(`5e720ecb...`), Windows 159,101,176 B (`b5f6ea1e...`).

The fix was an archive rebuild, not a host edit: `build-engine` with `opt=O0`,
`platforms=linux-x64`, `force=true` recompiled `deps/wabt/wasm-rt-*.c` and
republished `engine-linux-x64-static-o0.tar.zst`; `deps/pins.env` now carries
its hash. Do not edit the archive or the generated C locally. The 2026-12-04
host relink exposed the decode, fiber-stack and present bugs that the section
below records as fixed.

## WebGPU renders a visible frame (2026-12-05)

Command: `SDL_VIDEODRIVER=x11 DISPLAY=:0 WC_COOKIE_FILE=$HOME/mizg.txt
WC_PLACE=1818 WC_SETTINGS=/tmp/wcsettings-webgpu.json WEBLOX_RUN_MS=85000
./build-749/weblox`. The pinned Linux O0 archive is `9b769095…`
(136,928,796 B).

The window shows the Crossroads scene, its UI, leaderboard and hotbar.
Measured on that run: **166 shader modules, 42 pipelines, 104 command buffers,
12,204 draws, 103 presents**; the two 1366x699 passes record **99 and 40
draws**. `WEBLOX_GPU_READBACK=1` reports
`readback src 1366x699 nonblack=954834/954834` and the same for the acquired
surface texture. `xwd -id <client>` captures the client window (1366x699) and
shows the full frame; `xwd -root` still fails with `BadMatch` on this display.

### The three blockers

1. **A parked fiber's guest stack was overwritten by the host pump.** A gdb
   hardware watchpoint on the parked main-loop root's task box
   (`0xf78938 + 4`) caught an `i64_store_shared` in `w2c_WebClient_f152292`,
   reached from `weblox_http_pump` on the host stack while the root was
   suspended. It zeroed the task-box copies and the next `call_indirect` read
   ASCII `.com` as a table index. `fibers.c` now copies the live `[sp, base)`
   bytes to host memory on every suspend and restores them on resume (the JSPI
   contract). `capture_guest()` only updates the stack pointer; `base`/`end`
   are fixed when a fiber is created, because the instance's `g7`/`g6` describe
   whichever window is currently installed. Worker roots are excluded: the
   engine writes into a parked worker root's frame itself (measured 2026-12-05:
   12 bytes at frame offset 36, rewritten with pointers into the running
   fiber's stack window), so copying the pre-suspend bytes back over them made
   every worker start routine panic (`f996 -> f1000 -> f153221`, unreachable).
   Copying out without copying back left the run healthy (join, 10 HTTP
   requests in 8 s, zero traps), so a worker root's stack is engine-owned while
   parked.
2. **The GL swap covered the Vulkan image.** `main.c` calls
   `weblox_window_present()` every turn, and that called `SDL_GL_SwapWindow`
   even when the engine had presented through WebGPU. The GL drawable stayed at
   the initial 1280 width, so it covered all but the rightmost
   `1366 - 1280 = 86` px of the Vulkan frame — exactly the strip that was
   visible. Clearing the acquired swapchain image to a solid colour showed the
   same 86 px strip, and starting the window at 1366 px made it disappear.
   `weblox_window_present()` now returns early when `webgpu_surface_active()`.
3. **The cross-thread signal queue dropped replication chunks.** The queue was
   a fixed 64 slots and silently discarded data when full. One join received
   **964,420 B** on the replication stream but wrote **963,395 B** into the
   engine's ring (`WC_WT_DUMP_DIR` dumps both); the missing chunk made zstd
   report `Expected to decompress 14891 bytes but got -20` and the client
   disconnect with "Error while receiving data". The queue now grows with
   `realloc` and `weblox_wt_dispatch_pending` drains the whole backlog in one
   turn. After the fix the ring file is a byte-identical prefix of the QUIC
   file and the 85 s run has no decompression error or disconnect.

### Present mode: Mailbox, not FIFO (2026-12-06)

Chrome's `presentBrowserFrame` (`yi` in `WebClient.js`) creates an encoder,
copies the engine texture into `canvas.getContext("webgpu").getCurrentTexture()`
and submits; the compositor owns swap-chain pacing and the engine never waits
for a display.

A native FIFO surface does wait. In the 90 s run of 2026-12-06 the 250 ms+ frame
gaps were all one thing:

```
[stall] surface acquire 987 ms status=1
[stall] presentBrowserFrame 988 ms
[stall] turn=343619 total_ms=993 pump_ms=0 engine_ms=993 host_ms=0 present_ms=0
```

Six acquires between 957 and 991 ms, each inside `presentBrowserFrame`,
`pump_ms=0`, no parked fetch. That is the random freeze: `FIFO` made
`wgpuSurfaceGetCurrentTexture` wait for the compositor.

The surface now configures **`WGPUPresentMode_Mailbox`** by default;
`WEBLOX_PRESENT_MODE=fifo` restores the old mode, and `immediate`/`mailbox`
are still accepted. Same machine, 60 s each:

| run | acquires >250 ms | gaps >250 ms | worst gap | presents | uncaptured errors |
| --- | --- | --- | --- | --- | --- |
| FIFO, 90 s | 6 (957–991 ms) | 23 | 1751 ms | 3079 | 0 |
| Mailbox, 60 s | 0 | 7 | 1022 ms | 2624 | 0 |

The two runs have different lengths and presents, so compare the explicit stall
lines, not the raw counts: after the change no turn blocked in acquire or
present. The remaining 1 s gap had no `[stall]` line, i.e. the host was not
blocked inside a turn.

### Remaining gaps are engine worker streaming (2026-12-06)

`WC_STALL_LOG=1` now also prints one `[gap]` line per present gap over 250 ms:
gap length, turns since the previous present, the longest turn in the gap with
its pump/engine/host/present split, and the datagram/fetch deltas since the
previous present. `[slow]` is printed for shader-module, render-pipeline or
compute-pipeline creation over 50 ms. The first gap of an earlier 60 s run
reads:

```
[gap] t=3622ms gap=913ms turns=1514 max_turn=4ms (pump 0 engine 4 host 0 present 0) presents=12
```

In that run there were 8 gaps (worst 913 ms, 2,384 presents), **all before
11.4 s**; the last 48.6 s had none. Seven of the eight had a longest turn under
32 ms and no `[slow]` line, so the host was not blocked — the engine did not
call `presentBrowserFrame`. Two other 60 s runs had 11 and 18 gaps (worst 1,449
and 1,155 ms) with the same short-turn shape.

A focused 50 s run on 2026-12-06 attributes the remaining gaps to the engine's
worker threads. It made 11 gaps, the last at 17.7 s, then **no gap for the
remaining 32 s** (1,157 presents). Sampling `/proc/<pid>/task/*/stat` every
20 ms showed CPU busy in threads named `weblox-worker`, not in a host turn:

| gap | busiest worker CPU | all-thread CPU | max turn (engine) | parks |
| --- | --- | --- | --- | --- |
| 1,407 ms | 1.21 s | 1.73 s | 9 ms | 0 |
| 1,560 ms | 1.34 s | 2.99 s | 438 ms | 0 |
| 564 ms | 0.28 s | 0.93 s | 31 ms | 0 |

Every one of those `[gap]` lines reported `parks=0 blocks=0`; the datagram
delta was tens of packets, not a replication burst. The 438 ms turn in the
1.56 s gap was engine time, not host time; the worker CPU still dominates the
gap. These are the engine's asset decode/stream jobs running on its pthread
workers, and the renderer waits for them. They are not a host stall inside a
turn.

A 60 s run with **43 gaps** looked much worse, but it was still loading: it
made only 577 presents and `defaultLoadingScreenRemoved` arrives near the end
of its log. Loading-screen time must not be counted as steady-state gameplay.
The 20 s final run made 603 presents with no `[gap]` lines.

Focusing the X window is a confounder in short runs. The Weblox window was
mapped but `_NET_ACTIVE_WINDOW` named another window; raising/focusing it
raised the present count (500 presents/35 s focused versus 120/25 s before the
test), but the gaps remained. Focus is not the cause or the fix.

### The default WebGPU path is the Intel GPU (2026-12-06)

30 s focused runs, same settings and warm content cache:

| path | presents | gaps >250 ms | notes |
| --- | --- | --- | --- |
| WebGPU, default adapter | 1,165 | 7 | Intel UHD 620 (Vulkan) |
| WebGPU, `VK_ICD_FILENAMES=…/lvp_icd.json` | 142 | 18 | llvmpipe, ~8x fewer presents |
| GL, hardware | — | — | 52,459 `glDraw*` calls; GL does not increment `webgpu_presents` |
| GL, `LIBGL_ALWAYS_SOFTWARE=1` | — | — | 19,524 `glDraw*` calls |

The default run is not software Vulkan. Forcing llvmpipe makes the same join
much slower and adds gaps, so it is not a useful fallback for this stutter.
The GL path has no comparable present counter; its draw counts are not frame
counts.

The host loop also stops spinning between turns: `weblox_deferred_pump` reports
whether it ran anything, and `main.c` sleeps 1 ms when it did not, matching the
browser's MessageChannel yield. Turns over 60 s fell from 909,335 to
41,308–48,201. A no-idle-sleep 60 s run had 27 gaps and 1,770 presents; the
sleep is a CPU/parity change, not a gap fix.

## Present probe

`WEBLOX_GPU_READBACK=1` copies a presented texture into a host buffer and
counts non-zero RGB pixels. A surface texture is configured
CopyDst|RenderAttachment, so the probe adds `CopySrc` to the surface usage only
in this debug mode; a texture without CopySrc is skipped rather than submitting
an invalid command buffer. The present copy itself is the engine's
`CopyTextureToTexture` into the acquired surface, clamped to
`min(src, surface)`.

### Earlier decode fixes (what got the shader pack running)

These were fixed earlier on 2026-12-05 and are still in the path:

1. WGSL code is at `chain + 8`; the host used `g_label(chain + 8)`, which reads
   the length as a pointer. With `g_label_at(chain + 8)` four sampled modules
   decode to 865 / 704 / 5,101 / 7,596 B and the `Entry point "main" does not
   exist` errors disappear.
2. Compute-pass descriptors are decoded instead of passed as wasm32 guest
   pointers (the old path read a 32-bit `nextInChain` as native and trapped
   with `Call stack exhausted`).
3. `WGPU_STRLEN` (`0xFFFFFFFF`) is treated as a NUL-terminated guest string.
4. `emwgpuShaderModuleGetCompilationInfo(module, futureId, resultPtr)` writes
   the count at `resultPtr + 4`, the array at `+8`, then calls
   `emwgpuOnCompilationInfoCompleted(futureId, 1, resultPtr)`.
5. Object-table keys are the engine's `emwgpuCreate*` wrapper pointers, never
   dense host indices.
6. The present copy extent is clamped to the acquired surface texture.

### Open issues

- **Fixed 2026-12-06:** Dawn rejected one pipeline variant with `Vertex
  attribute slot 11 used in ([ShaderModule], [EntryPoint "main"]) is not
  present in the VertexState`. The host capped vertex buffers/attributes at 8
  while the engine used 9 (a `[gpu] vertex attributes=9` trace). The caps are
  now 32 (`GPU_MAX_VBUFS`/`GPU_MAX_ATTRS`), and a 60 s run logged **0**
  `uncaptured error` lines.
- Two sessions died with `FatalRuntimeError (RSL - panic: 4472ae0-Event,10)`
  after `join: initialized dm`: one at 52 s while the player moved
  (`W`/`A`/`D`/`S`), one at 118 s with no input at all. Other runs of 50–85 s
  survived, so the timing varies and it is neither a fixed timer nor input
  alone; the host printed `RBXCRASH` and exited. Not diagnosed yet.
- `WEBLOX_PRESENT_CLEAR=1` (solid-colour present test), `WEBLOX_PRESENT_MODE=`
`fifo|mailbox|immediate` (default `mailbox` since 2026-12-06), `WEBLOX_GPU_TRACE=1`
  (pass/draw/window sizes), `WC_WINDOW_SIZE=WxH` (initial window size) and
  `WC_WT_DUMP_DIR=<dir>` (QUIC vs ring stream dumps) are the diagnostics added
  with these findings; all are opt-in.

The 0.749 O3 rebuild (run `47445526632`) ended `failure` only because its
`linux-x64` leg died in **Compile engine objects** after 1h12m (annotation:
`The hosted runner lost communication with the server`; the log never uploaded).
The other legs were not cancelled (`fail-fast: false`, per-job Publish):
`macos-arm64` published O3 at 02:05:04Z and `windows-x64` at 00:38:43Z. Both
assets were downloaded, hashed and pinned (`95621875…` / `82c82e2d…`, `WC.h`
`5f58ea91…`). The `platforms=linux-x64` rerun, `47473647819`, published the Linux
O3 archive on 2026-12-05 (126,355,803 B, `3de3e78f…`, 2 h 6 m 46 s). Run
`47564885723` has since replaced the Linux and Windows O3 archives with
trap-hook builds (97,508,779 B `79ed5670…` / 103,399,907 B `fbb83613…`); the
macOS O3 archive is still the one from `47445526632` because its Apple-clang
rebuild was cancelled at GitHub's 6 h job cap; that leg now uses Homebrew LLVM
18.1.8.
