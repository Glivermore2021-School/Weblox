# Rendering: WebGPU first, GL as a fallback

The engine has two renderer backends and picks one at start-up from
`applicationSettings.FFlagWasmPreferWebGPU`. This host has code for both, one
of them has run real GL calls, and neither has produced a visible frame. The
decision below is about **order**, not about dropping one.

## The two paths

| Path | Host code | Engine side | Selected by |
| --- | --- | --- | --- |
| GL ES 3 | `src/gl.c`, 1,317 lines, 103 `w2c_env_gl*` definitions | `gl*` imports, `shaders_glsles3_web.pack` | `FFlagWasmPreferWebGPU=False` |
| WebGPU | `src/webgpu.c`, 1,610 lines, 57 `wgpu*`/`emwgpu*` names through `webgpu_dispatch()` | `wgpu*` imports, WGSL pipelines | `FFlagWasmPreferWebGPU=True` |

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

**WebGPU is used, but stops before the shader pack.** Corrected 2026-12-04:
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

Why it traps: the then-pinned O0 archive (`914990cc...`, built 2026-12-02 by
run 46934440397) carries `rt-wasm-rt-impl.o`. `deps/wabt/wasm-rt-impl.c` was
patched on 2026-12-03 to return for `WASM_RT_TRAP_UNALIGNED` (the generated
helper performs the x86 access after the call; a 1,500-turn run trapped at
`i64.atomic.load` and `i32.atomic.rmw.add`). But `CMakeLists.txt` deliberately
does not link `wc_runtime` in prebuilt static mode - the archive is the only
carrier of the WABT runtime - so the archive's unpatched `wasm_rt_trap`
longjmps and the renderer iteration dies. Source mode links the patched
runtime.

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
its hash. Do not edit the archive or the generated C locally. A host relink on
2026-12-04 is what exposed the current blocker below.

## Current WebGPU state: shaders compile, present runs, frame still black (2026-12-05)

Command: `SDL_VIDEODRIVER=x11 DISPLAY=:0 WC_COOKIE_FILE=$HOME/mizg.txt
WC_PLACE=1818 WC_SETTINGS=/tmp/wcsettings-webgpu.json WEBLOX_RUN_MS=45000
./build-749/weblox`. The pinned Linux O0 archive is `9b769095…`
(136,928,796 B).

### What was wrong

1. **WGSL source was decoded at the wrong offset.** `WebClient.js` `Tc` reads
the shader chain as `{nextInChain, sType, code StringView}` and copies the
code from `chain + 8`. The host used `g_label(chain + 8)`, which reads the
label at `chain + 12`; that is the string **length**, so the code pointer was
a small integer and the copied bytes were garbage. Dawn rejected every
entry point (`Entry point "main" does not exist`). The host now uses
`g_label_at(chain + 8)` and `g_copy_guest_string()` into a full-size buffer.
Sampled source sizes are 865, 704, 5,101 and 7,596 bytes.
2. **The compute-pass descriptor was passed through as a wasm32 guest
pointer.** Native Dawn read the 32-bit `nextInChain` as a 64-bit pointer and
the run died with `Call stack exhausted`. The descriptor is now decoded
(label only; timestamp writes not yet translated).
3. **`WGPU_STRLEN` was treated as a 4 GB length.** wasm32 passes `0xFFFFFFFF`
for a NUL-terminated string. `g_label_at` and `g_copy_guest_string` now scan
to the terminator for that sentinel.
4. **Compilation-info completion was never signalled.**
`emwgpuShaderModuleGetCompilationInfo(module, futureId, resultPtr)` fills
`count` at `resultPtr + 4` and the array pointer at `+8`, then must call
`emwgpuOnCompilationInfoCompleted(futureId, 1, resultPtr)`. The old handler
wrote at the future id (wrong argument) and returned silently, leaving the
render job on a future that never resolved.
5. **Object-table keys are engine wrapper pointers.** The engine's
`emwgpuCreate*` exports return guest wrapper pointers; those pointers are what
the engine stores and passes back. A dense `1,2,3…` host index used as a
`WGPUTextureView`/pass/pipeline pointer makes the engine make an indirect
call through an integer address. Buffer/texture/shader imports receive the
engine key directly; the remaining `wgpu*` creates obtain one from
`emwgpuCreate*`. A failed wrapper allocation now returns null instead of a
dense index.
6. **Present did not clamp the copy.** `WebClient.js` `yi` copies
`min(srcW, canvasW) × min(srcH, canvasH)`. The host now clamps the extent to
the acquired surface texture before `CopyTextureToTexture`.

### What is measured now

A 45 s run (pass-1 log) reports **81 shader modules, 5 pipelines, 4 command
buffers, 177 draws, 4 presents**. Six sampled render passes each have one
colour attachment with a non-null view, `loadOp=Clear` and `storeOp=Store`;
one also carries a depth attachment. Their targets are **4096x7680** and
**128x128** (font/glyph atlases), not 1366x699; no scene pass appears before
the trap. There are no Dawn validation errors from shader creation at this
stage.

A separate run with `WEBLOX_GPU_READBACK=1` copies the presented engine
texture into a host buffer (256-byte row pitch, mapped and counted) and
reports **`readback 1366x699 nonblack=0/954834`** for presented frames 2 and
3, while the engine made 175 draws and 3 presents. The frame is therefore
still black: the draws/passes are issued, but the sampled presented texture
has no non-zero RGB pixels. No X11 screenshot exists on this display
(`xwd`/Pillow `X_GetImage` return `BadMatch`); this readback is the pixel
evidence.

The loader/event loop still traps, nondeterministically:
`[def] main_loop_iteration trapped: Unreachable instruction executed`, then
`Invalid call_indirect or return_call_indirect`. gdb at `wasm_rt_trap(6)`
lands in `func_types_eq_slowpath` via `w2c_WebClient_f4569`. The earlier
“table index 0 / null callback” reading did **not** reproduce; the frame read
currently decodes to `0x6d6f632e` (ASCII `.com`), so gdb's frame/index read is
not reliable and no table-index claim is made.

### Next

Trace the callback/table entry that `f4569` dispatches after a network/fiber
resume. The trap is in the loader/event loop rather than a Dawn validation
error, and it is what prevents a stable sequence of post-load frames. The
readback probe is the gate for any visible-frame claim: it must report a
non-zero pixel count on a scene frame, not a loading frame.

The O3 all-platform build (run `47445526632`) was still `in_progress` at
2026-12-05T00:50Z; no O3 asset or hash is claimed.
