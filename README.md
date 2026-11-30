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
| `prebuilt` | default | downloads `engine-<platform>.tar.zst`, links the shared library | Linux, macOS |
| `source` | `-DWEBLOX_ENGINE_MODE=source` | downloads `generated-c.tar.zst`, compiles 688 MiB of C locally | Windows, debugging |

`source` defaults to `-DWEBLOX_ENGINE_OPT=O0` because it is a validation gate;
shipped bundles are built at O3 by `build-engine.yml`.

Why Windows uses `source`: the published DLL exports the `WC.h` API but **not**
the `wasm_rt_*` runtime, so it cannot satisfy the host's own engine calls.
Linux and macOS shared libraries export the runtime (31 symbols) and work.

## Layout

| Path | What |
| --- | --- |
| `src/` | host sources; imports are named exactly as in generated `WC.h` |
| `src/host.h`, `src/guest.h` | guest-memory access; every address is a bounds-checked `u32` |
| `deps/wabt/` | WABT 1.0.42 runtime, pinned for ABI compatibility |
| `deps/pins.env` | every download hash, single source of truth |
| `cmake/FetchAsset.cmake` | hash-verified download and unpack |
| `tools/gen_stubs.py` | generates no-op imports from `WC.h` |
| `tools/make_overlay.py` | build-directory VFS overlay for WABT's atomic stubs |
| `.github/workflows/` | `build-engine.yml`, `host-smoke.yml` |

## Documentation

| File | Contents |
| --- | --- |
| [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) | the two blocks, import surface, fibers, threads, memory |
| [`docs/ENGINE.md`](docs/ENGINE.md) | engine pins, how it is built, symbol limits, update procedure |
| [`docs/RELEASE.md`](docs/RELEASE.md) | release streams, artifact set, build order |
| [`docs/CI.md`](docs/CI.md) | both workflows in detail, dependency pinning |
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

The per-platform compile is **serial** (one clang at a time over `WC_*.c`), so
these numbers track single-core speed, not core count — which is why the 3-core
M1 beats the 4-core Linux box. Parallelising translation units is the single
biggest available speedup.

For contrast, the **host** gate is fast: `host-smoke` on the prebuilt engine took
1 m 15 s on `ubuntu-latest` and 2 m 03 s on `macos-latest` (run 46325740516).
Only the engine build is slow.

### Engine size and symbol surface

- generated C: ~688 MiB, 154,550 functions, ~92 MB of code
- `engine-linux-x64.so`: 312,664,848 bytes, 169,886 `w2c_WebClient_f*`,
  31 `wasm_rt_*`, 7 `wasm2c_WebClient_*` exports
- **Windows cannot export all of them.** PE caps exports at 65,535 and
  `lld-link` enforces it (`too many exported symbols`). Windows needs a curated
  list — `WC.h` API + `wasm_rt_*` + the hooks the host actually calls.

### The engine imports no WebGPU

`grep -c wgpu` over every `WC.h` — the 32-TU generated set and all three
static archives — returns **0**. The wasm module renders through WebGL ES only,
so `src/webgpu.c` is a complete Dawn facade (instance, adapter, device, native
surfaces on Windows/Metal/X11, plus a name dispatcher) that no engine build can
reach today. Do not invest in it until an engine build actually imports the
symbols: check `grep -c wgpu WC.h` first.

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
- **GL ES is the only renderer this engine can use.** Every `WC.h` in the
  generated set imports **zero** `wgpu*` symbols, so the wasm module never
  calls WebGPU and `webgpu.c` has no caller; see the finding below. SDL3 is
  required, Dawn is optional (`-DWEBLOX_DAWN_LIBRARY`). The `WEBLOX_HAVE_*`
  switches are for bisecting a broken dependency, not for shipping a crippled
  client.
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
- **WABT version provenance is unconfirmed.** `deps/wabt/` is 1.0.42; the
  reference engine was generated by `wasm2c` 1.0.36. Runtime and generator must
  agree on the module ABI. Verify before trusting a mixed pair.
- **Windows resolved engine constants through a DLL it no longer links.**
  `dll_constant()` in `src/main.c` called `GetModuleHandleA(
  "engine-windows-x64.dll")`, but since the static switch there is no DLL, so
  every Windows smoke run aborted with `missing DLL constant
  wasm2c_WebClient_max_env_memory` (runs 46337298052, 46339935804,
  46340068104). The lookup is now compiled only for
  `-DWEBLOX_ENGINE_LINKAGE=shared` (`WEBLOX_ENGINE_DLL`); static and source
  builds link the symbols. Hidden by `continue-on-error` on non-Linux legs, so
  a green run does **not** mean Windows passed.
- **Windows prebuilt is incomplete** until the DLL exports `wasm_rt_*`
  (legacy `shared` bundle only; the static archive carries them).
- **Cloudflare WARP is required** for Roblox reachability from this network.
- **One engine instance per process** — the module reserves 2 GiB of shared
  memory before any of its own logic runs.
