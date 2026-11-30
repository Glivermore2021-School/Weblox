# Weblox — C host

A clean, portable C11 host for the wasm2c-generated Roblox WebClient engine.
No browser, no C++, no Rust, no generated-source edits.

This branch (`host-c`) is the C host. `main` holds the older Isolated Web App
build, which is a separate, working artifact — this branch does not replace it.

## Build

Requires CMake 3.20+, `zstd`, Python 3 and a C11 compiler.

```sh
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
```

CMake reads `deps/pins.env`, downloads the pinned engine bundle and `WC.h` from
the Release named by `WASM_VERSION`, verifies SHA-256, and generates the import
stubs from `WC.h`. A passing smoke test prints `SMOKE_OK`.

Offline: drop the bundle and header into `.cache/engine/` and point
`WEBLOX_ASSET_DIR` at it — nothing is fetched twice.

## Engine modes

| Mode | Flag | What it does | Use |
| --- | --- | --- | --- |
| `prebuilt` | default | downloads `engine-<platform>-static-o3.tar.zst`, links the static archive | all three platforms, shipping |
| `source` | `-DWEBLOX_ENGINE_MODE=source` | downloads `generated-c.tar.zst`, compiles 688 MiB of C locally | generated-C validation, debugging |

`source` defaults to `-DWEBLOX_ENGINE_OPT=O0` because it is a validation gate;
shipped bundles are built at O3 by `build-engine.yml`.

Static is the only shipped shape: a `.a`/`.lib` has no export table, so the PE
65,535-symbol ceiling and the old DLL's missing-`wasm_rt_*` problem do not
exist. Whole-archive linking is required — see `docs/ENGINE.md`.

## Layout

| Path | What |
| --- | --- |
| `src/` | host sources; imports are named exactly as in generated `WC.h` |
| `src/host.h`, `src/guest.h` | guest-memory access; every address is a bounds-checked `u32` |
| `deps/wabt/` | WABT 1.0.42 runtime, pinned for ABI compatibility |
| `deps/pins.env` | every download hash, single source of truth |
| `cmake/FetchAsset.cmake` | hash-verified download and unpack |
| `tools/gen_stubs.py` | generates no-op imports from `WC.h` |
| `tools/make_overlay.py` | old-bundle atomic redirect + trap tracing; the new bundle needs no redirect |
| `tools/patches/` | pinned wasm2c patches for `1ef` generation |
| `.github/workflows/` | `build-engine.yml`, `host-smoke.yml`, `host-smoke-macos.yml` |
| `.github/actions/verify-toolchain/` | the tool/repo check both host workflows share |

## Documentation

| File | Contents |
| --- | --- |
| [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) | the two blocks, import surface, fibers, threads, memory |
| [`docs/ENGINE.md`](docs/ENGINE.md) | engine pins, how it is built, symbol limits, update procedure |
| [`docs/RELEASE.md`](docs/RELEASE.md) | release streams, artifact set, build order |
| [`docs/CI.md`](docs/CI.md) | all three workflows in detail, dependency pinning |
| [`docs/ENGINE-SOURCE.md`](docs/ENGINE-SOURCE.md) | what is inside the wasm, the JS loader contract, the WebGPU discrepancy |
| [`docs/ENGINE-UPDATE.md`](docs/ENGINE-UPDATE.md) | the per-client engine update runbook |
| [`docs/INEXPERIENCE.md`](docs/INEXPERIENCE.md) | `InExperience.rbxm` contents, bytecode layout, signatures |
| [`docs/ENGINE-ARTIFACTS.md`](docs/ENGINE-ARTIFACTS.md) | static-only decision, CI matrix, cross-platform gaps |
| [`docs/REFERENCE-BUILDS.md`](docs/REFERENCE-BUILDS.md) | builder history and its non-obvious decisions |
| [`docs/ENGINE-PRIOR-ART.md`](docs/ENGINE-PRIOR-ART.md) | native C-ABI compiler survey and why patched wasm2c wins |
| [`docs/HOST-PARITY.md`](docs/HOST-PARITY.md) | Pluto → Weblox module map and the missing host package |
| [`AGENTS.md`](AGENTS.md) | rules for AI agents — documentation duty, hard constraints |

**Contributors and agents: update this README in the same change that produces a
new finding.** Add it to the findings list below and, if it needs detail, a file
under `docs/`.

## Findings

Measured against `version-1ef59424f70d4932` unless stated otherwise.

### Build cost (O3, GitHub-hosted runners)

| Leg | Runner | Duration |
| --- | --- | --- |
| macos-arm64 | `macos-latest` (3 vCPU M1) | 78 m 39 s |
| linux-x64 | `ubuntu-latest` (4 vCPU) | 91 m 31 s |
| windows-x64 | `windows-latest` (4 vCPU) | 118 m 40 s |
| total wall clock | 3 runners in parallel | 118 m 53 s |

Those are the **serial** numbers (one clang at a time), kept as the baseline.
The compile loop is now parallel: the first parallel O3 run (`46337305984`, old
`f807` bundle) measured **53 m 16 s** on linux-x64, **53 m 03 s** on
macos-arm64 and **1 h 05 m 54 s** on windows-x64 — total wall clock
**65 m 54 s**. The parallel O0 run took **21 m 06 s**.

The `1ef` O3 run (`46357319020`) is far slower for the same 32 TUs:

| Leg | `f807` (46337305984) | `1ef` (46357319020) | Ratio |
| --- | --- | --- | --- |
| macos-arm64 | 53 m 03 s | **4 h 11 m 02 s** | 4.7x |
| linux-x64 | 53 m 16 s | **2 h 25 m 08 s** | 2.7x |
| windows-x64 | 1 h 05 m 54 s | **1 h 17 m 20 s** | 1.2x |
| total wall clock | 65 m 54 s | **4 h 11 m 13 s** | 3.8x |

The cause is **unknown**. The `1ef` bundle is bigger (generated C ~2.3 GB, wasm
102,268,042 B), but input size does not explain 4.7x on macOS next to 1.2x on
Windows, and the run records no per-TU timing. Measuring that before the next
client update is the open question; see [`docs/ENGINE.md`](docs/ENGINE.md).

For contrast, the **host** gate is fast: `host-smoke` on the prebuilt engine took
1 m 15 s on `ubuntu-latest` and 2 m 03 s on `macos-latest` (run 46325740516).
Only the engine build is slow.

`wamrc` (WAMR's AOT compiler) would skip the 2.3 GB C compile, but it is not a
drop-in: its object output needs the WAMR runtime and native import
registration, and its documented SIMD support is x86-64-only, so it cannot
replace the macOS ARM64 leg. Codegen time on this module is unmeasured. See
[`docs/ENGINE-PRIOR-ART.md`](docs/ENGINE-PRIOR-ART.md).

### macOS links 370 MB of arm64 text through a thunk budget

`__TEXT` is `0x16ab0000` (380,043,264 B) and `__text` is `0x16147848`
(370,444,360 B), past arm64's ±128 MB `b`/`bl` reach. Apple's ld-prime fails
outright (`fixup error (kind=arm64_b26)` at `_main`+0x34, displacement
370,445,196 — run 46439081510) and refuses to insert thunks. `ld64.lld` does
insert them, but 100 and 32768 both failed with `createThunk: FIXME: thunk
range overrun` (runs 46448289779, 46474528579).

The reserve is the lever, and it must be sized from the input, not from LLD's
default of 256. In LLVM 23.1.6 `--slop_scale` is not padding: it is only the
reserve compared with the next input section's end in
`TextOutputSection::finalize`, while `createThunk` appends to the section end
and aborts once that end is 128 MB past the call site. The largest input
section in the pinned archive is **27,242,984 B**, so 32768 × 12 B = 393 KB
could never cover that step. **4,000,000 × 12 B = 48 MB** links and the smoke
test passes: `1/1 smoke` in 2.84 s, job 3 m 42 s (run 46476201055).

A macOS link attempt is minutes, not the 4 h engine build: that leg downloads
the pinned archive and only links.

**The queue is the expensive part, not the link.** Run 46448289779 was created
at 15:15:54 and its macOS job did not start until 15:41:33 — **25 m 39 s of
`macos-latest` queueing** for a 2 m 19 s link. Optimising the link is not where
the time goes. Details and the open measurement in
[`docs/ENGINE.md`](docs/ENGINE.md#linking-on-macos).

**A macOS job that never gets a runner is cancelled at 15 m 00 s and drags the
run down with it.** In run 46462624951 the macOS job (`142002685353`) was queued
at 16:30:16, never acquired a runner (`runner_name` empty, zero steps) and was
cancelled at 16:45:16; the run concluded `failure` even though Linux (1 m 41 s)
and Windows (3 m 57 s) had passed. Upstream documents the cause: a macOS arm64
machine is assigned but never comes online, so the job is re-queued and
cancelled after ~15 minutes, and a re-run usually gets a working machine
(`actions/runner-images#15291`). macOS therefore runs in its own workflow,
`host-smoke-macos.yml`, so an acquisition failure cannot red the
Linux/Windows gate. See [`docs/CI.md`](docs/CI.md#host-smoke-macosyml).

### `1ef` changed one import signature

`rbx_wasm_rna_connect_js` gained a 14th argument at the end; `f807` passed 13.
`WebClient.js` (`ja`) shows the order is `id, url, certHashes[], count,
receiveDataPtr, receiveHeadPtr, receiveTailPtr, receiveSlotSize,
receiveSlotCount`, then four flags (stream-error reporting, `fixConnOwnership`,
a datagram writable-compat mode, handshake reporting), then the new argument,
which the JS passes to `setInterval(statsPoll, ms)` as a stats poll period. The
host uses the first nine and ignores the flags and the interval, since its
transport is native.

A mechanical arity comparison of all **336** `w2c_env_*` declarations in the
shipped `WC.h` against the **209** the host defines reports this as the only
mismatch. It failed all three legs of `host-smoke` 46436190888 with
`conflicting types for 'w2c_env_rbx_wasm_rna_connect_js'`; the host signature
now matches, and `docs/ENGINE-UPDATE.md` has the check as a checklist item.

### Engine generation is measured

WABT 1.0.42 plus `tools/patches/0001..0003` generated the `1ef` bundle in
**93 s**: 32 `WC_*.c`, ~2.3 GB; `WC.h` 288,369 B; `WC-impl.h` 8,596,155 B. It
has **342 imports, 336 declared, 0 missing**, and `WC_16.c` (52 MB) compiles
with clang in **18 s, 0 errors**. The pinned O3 archives are now the `1ef`
bundle: linux 96,054,944 B, macos 146,919,770 B, windows 101,579,008 B, and the
linux archive's `include/WC.h` hashes to the pinned `d44188d6…`. That header
check is what proves an archive is the `1ef` build and not a stale upload. See
`docs/ENGINE-PRIOR-ART.md`.

### Engine size and symbol surface

- generated C: 32 files, ~2.3 GB on disk, 154,550 functions
- `engine-linux-x64.so`: 312,664,848 bytes, 169,886 `w2c_WebClient_f*`,
  31 `wasm_rt_*`, 7 `wasm2c_WebClient_*` exports
- linux-x64 O3 static executable: **296,473,616 bytes** (O0 was 962 MB), no
  engine dependency, smoke passes
- **Windows cannot export all of them.** PE caps exports at 65,535 and
  `lld-link` enforces it (`too many exported symbols`). Windows needs a curated
  list — `WC.h` API + `wasm_rt_*` + the hooks the host actually calls.

### The old bundle omitted WebGPU; the new generation does not

Measured on the pinned old `f807` build:

- `WebClient.wasm`: 342 import entries — 336 from `env` (335 functions +
  memory) and 6 from `wasi_snapshot_preview1`. Of the env functions, **59 are
  GPU-named** (`wgpu*`, `emwgpu*`, `emscripten_webgpu_get_device`,
  `getWebGpuTimestampInterval`) and **103 are `gl*`**.
- `WebClient.js`: the `env` object has 343 keys — 335 env functions + `memory`
  + 7 WASI functions — with the same **59 GPU** and **103 GL** names. The JS
  therefore matches the wasm exactly; a grep over the whole file reports more
  because it also counts wasm exports and helpers.
- The old pinned `WC.h`: **0** GPU names and 273 unique `w2c_env_*` function
  names (`memory` excluded; one name, `instance`, is not a wasm import). Of the
  wasm's 335 env functions, 272 match after undoing wasm2c's `0x5F` mangling.
  **63 are missing**: the 61-import WebGPU surface (59 GPU-named imports plus
  `presentBrowserFrame` and `applyPendingBrowserCanvasResize`) and two newer
  web-client hooks, `js_web_client_ms_since_navigation` and
  `js_web_client_wasm_cache_state`.

So the client is built with both renderers and selects at runtime
(`preinitializedWebGPUDevice`), but the old `f807` bundle has the whole WebGPU
surface stripped and predates two client hooks. `src/webgpu.c` is a complete
Dawn facade with no caller until that bundle is replaced.

The new `1ef` generation does not have that gap. WABT 1.0.42 plus
`tools/patches/0001..0003` produced a `WC.h` with **336 declared imports and 0
missing**; generation took 93 s and `WC_16.c` (52 MB) compiles in 18 s with 0
errors. See `docs/ENGINE-PRIOR-ART.md`. The O3 archives are still the old
`f807` bundle, so the shipped engine remains GL-only until they are rebuilt and
re-pinned. Do not say "the engine imports no WebGPU": that was true only of the
old generated C.

### Version resolution

`WASM_VERSION` in `deps/pins.env` is `version-<clientVersionUpload>-RobloxWebClient`.
That value comes from:

```
https://clientsettings.roblox.com/v2/client-version/WebClientApp
```

**Not** `WindowsPlayer` — it reports a different hash (`version-2c6fd5e09aaf4cfa`
at the same client version) and every `webclient/` asset on that hash returns
403. Do not scrape `play.roblox.com` either; its HTML carries no version.

### SDL3 is the portability layer

The host does not carry its own `#ifdef` shims where SDL3 already solves the
problem. Monotonic time is `SDL_GetTicksNS`, directory creation is
`SDL_CreateDirectory`, randomness is `SDL_rand_bits`. That removed every
`windows.h` include from `asm_const.c`, `imports.c` and `opfs.c`, and with them
the `clock_gettime` / `QueryPerformanceCounter` and `mkdir` / `_mkdir` pairs —
the exact code that broke the Windows gate twice.

Remaining platform `#ifdef`s are only where no linked library covers the case:
raw UDP sockets in `webtransport.c` (ngtcp2 takes I/O callbacks, not sockets).

### Decisions: WebTransport, and both renderers

- **Transport is WebTransport, not RakNet.** RakNet needs the same native
  `User-Agent` override **and** a patched wasm module; the module's scripts are
  signed, so every client update becomes a re-port. WebTransport needs host work
  only: craft `gameFqdn`, send the native `User-Agent` on the join, and
  implement the `rbx_wasm_rna_*` WebTransport imports. QUIC is therefore a
  required dependency, and `ngtcp2` + `nghttp3` is curl's only non-experimental
  HTTP/3 stack.
- **The wasm supports GL and WebGPU; the generated C is GL-only.** The pinned
  wasm imports 59 GPU symbols and the loader provides them, but every shipped
  `WC.h` omits the whole GPU surface. `webgpu.c` is a complete Dawn facade with
  no caller until the C is regenerated. See the finding below and
  `docs/ENGINE-SOURCE.md`. SDL3 is required, Dawn is optional
  (`-DWEBLOX_DAWN_LIBRARY`).
- Chromium does **not** use Cloudflare's `quiche` (Rust); it uses Google's
  **QUICHE** (C++, little-endian only). Not a fit for a C11 host.

### Assets at the CDN root

`WebClient.js` (165,774 B), `WasmPlayer.js` (38,371 B) and
`audio-processor-fast.js` are served next to `WebClient.wasm`. `WebClient.js`
builds the `importObject`, so it is the authoritative description of what each
`w2c_env_*` hook must do. `WasmLoader.js` and `worker-prelude.js` do not exist
there (403).

## Known constraints

- **Two Windows portability bugs, both caught by the gate.**
  `src/imports.c` called `clock_gettime(CLOCK_REALTIME)` (run 46325740516) — now
  C11 `timespec_get(&ts, TIME_UTC)`. `src/opfs.c` used `_mkdir` without
  `<direct.h>` (run 46328475841) — include added. Both are the same class:
  POSIX-only names reached through an unguarded path.
- **Generator provenance is pinned; the old bundle is not.** `deps/wabt/` is
  1.0.42. The new `1ef` generation uses WABT 1.0.42 plus
  `tools/patches/0001..0003`; it measures 342 imports, 336 declared, 0 missing.
  The pinned O3 archives and `WC.h` still come from the old `f807` bundle, whose
  exact generator is unknown. Do not mix the new `WC.h` with the old archive;
  publish and re-pin the new bundle together.
- **Windows engine-constant lookup was broken by the static switch (fixed).**
  `dll_constant()` in `src/main.c` called `GetModuleHandleA(
  "engine-windows-x64.dll")`, but a static build has no DLL, so every Windows
  smoke run aborted with `missing DLL constant
  wasm2c_WebClient_max_env_memory` (runs 46337298052, 46339935804,
  46340068104). It is now compiled only for the legacy shared path; static and
  source builds link the symbols. The failure was hidden by `continue-on-error`
  on non-Linux legs, which `host-smoke.yml` no longer sets.
- **Windows prebuilt is no longer incomplete.** The static archive carries the
  `wasm_rt_*` runtime; the old DLL limitation applied only to the shared
  bundle.
- **Cloudflare WARP is required** for Roblox reachability from this network.
- **One engine instance per process** — the module reserves 2 GiB of shared
  memory before any of its own logic runs.
