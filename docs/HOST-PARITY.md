# Host parity: Pluto (Windows) → Weblox (cross-platform C)

The original host lives in `~/pluto-roblox/weblox-windows-host` (C/C++, Win32)
with a WPF UI in `weblox-ui`. The Weblox C host is the cross-platform rewrite.
This file records what carried over, what is intentionally absent, and what is
actually missing before `build-host` can exist.

## Module map

| Pluto module | Weblox equivalent | State |
| --- | --- | --- |
| `web_input.c` (Win32 input) | `window_sdl.c` (SDL3) | ported |
| `asset_http.c`, `web_fetch.c`, `assets.c` | `http.c`, `fetch.c`, `fs.c`, `vfs.c` | ported |
| `opfs.c` | `opfs.c` | ported |
| `fibers.c` | `fibers.c` (minicoro) | ported |
| `atomics.c` | `atomics.c` + `futex.c` + VFS overlay | ported |
| `mailbox.c`, `workers.c` | `mailbox.c`, `thread.c`, `deferred.c` | ported |
| `host_info.c` | `host_info.c` | ported |
| `lifecycle.c` + `build.py` | `main.c`, `prepare.c`, CMake | ported |
| `web_transport.c` + Rust helper | `webtransport.c` (ngtcp2/nghttp3) | replaced |
| `weblox_overlay.cpp` | — | not ported |
| `web_audio.c` | — | not ported |
| `web_video.c` | — | not ported |
| `web_games_api.c` | — | not ported |
| `web_ipc.c` | — | not ported |
| `web_luau*.c`, `luau_bridge.cpp` | — | intentionally separate |
| WPF `weblox-ui` | — | not part of the public host |

## What "not ported" means

The pinned `1ef` `WC.h` (`d44188d6…`) contains **zero** audio, video, luau and
overlay imports. Those Pluto modules therefore do not satisfy wasm imports;
they implement engine **exports** or host-side services called through other
mechanisms. A missing `.c` file is not automatically a missing import.

**Build scope:** that zero is a fact about this header, not a rule for every
future client: imports are added and removed between builds, so re-run
`tools/wasm_imports.py` (`docs/ENGINE-UPDATE.md`) before assuming a Pluto
module is or is not needed.

The honest check is:

1. list the Pluto module's exported functions and the imports it satisfies;
2. grep the generated `WC.h` and the engine export list for them;
3. only then call it a gap.

Do not port a 6,000-line module on the assumption that its filename is a
feature the host needs.

## Deliberate exclusions

- **Luau / executor.** The public host has no Lua dependency. Script execution
  is an add-in built against the engine's own Luau API; the executor is a
  separate private build that consumes the host and engine libraries
  (`docs/ARCHITECTURE.md`, `docs/RELEASE.md`).
- **WPF UI.** `weblox-ui` is Windows-only C#. It is an executor shell, not a
  renderer; the game's own UI is drawn by the engine.

## The host package

`build-host` used to be a plan because the host had no distributable shape. It
has one now.

`CMakeLists.txt` builds `webloxhost` from every source except `main.c`, and
`weblox` from `main.c` plus that library. The generated import stubs and
yyjson are compiled **into** the archive: a static archive carries its own
objects, and CMake cannot fold a linked OBJECT library into one. Install rules
write headers, the archive, `weblox.pc` and `meta.json`, and
`.github/workflows/build-host.yml` packages `host-<platform>.tar.zst` and
`weblox-<platform>.tar.zst` on all three legs; a dispatch with `publish=true`
attaches both to the engine tag the host was built against.

### What installs

Measured on Linux x86-64 (GNU 14.2.0, CMake 3.31.6, Release, pinned 0.749 O3
archive, Dawn enabled): 27 files, `libwebloxhost.a` 995,822 B. This is the
Dawn-enabled package; the pre-Dawn tree was 24 files / 726,224 B.

```
prefix/
  bin/weblox
  include/wasm-rt.h                 # WC.h includes these two by name
  include/wasm-rt-exceptions.h
  include/weblox/*.h                # 18 host headers
  include/weblox/wasm-rt-impl.h     # included by deferred.h and fibers.h
  lib/libwebloxhost.a
  lib/libwebgpu_dawn.so             # the pinned backend
  lib/pkgconfig/weblox.pc
  share/weblox/meta.json            # host/engine pairing + toolchain
  share/weblox/data/meta.json       # the asset list registered at boot
```

Two things can land in the prefix that do not belong to this package: `bin/weblox`
(its own tarball) and, when curl was built from source as it is on the CI
runners, curl's own install rules, which put `libcurl.so*` in `lib/`.
`build-host.yml` therefore copies named paths into the tarball instead of
tarring the prefix — the first run packed the 369 MB binary into the host
tarball that way, which made a 1 MB library package into a 99 MB download.

With system SDL3 and curl, `cmake --install` writes exactly the 27 files above.

The engine is **not** in this package. `weblox.pc` names
`${libdir}/libwebloxengine.a`, so the engine tarball is extracted into the same
prefix; `WC.h` and the archive come from there. `meta.json` records the pairing
so a host tarball is never ambiguous about the engine it was built against.

### The link line is the interface

`weblox.pc` is generated from `cmake/weblox.pc.in`. For a Linux build it is:

```
Cflags: -I${includedir}/weblox -I${includedir}
Libs: -L${libdir} -Wl,--whole-archive ${libdir}/libwebloxengine.a
      -Wl,--no-whole-archive -Wl,--whole-archive ${libdir}/libwebloxhost.a
      -Wl,--no-whole-archive -lSDL3 -lcurl -lngtcp2 -lnghttp3
      -lngtcp2_crypto_ossl -lssl -lcrypto -lwebgpu_dawn -lpthread -lm -ldl
```

Both archives are force-loaded. The engine needs it because it reaches its own
code through function tables (`docs/ENGINE.md`); the host needs it because it
carries the generated import stubs, and the engine's imports only exist once
the engine has been loaded. Backend libraries are appended only when the
configure that produced the package linked them, so a `.pc` never advertises a
backend that was skipped.

Three ordering facts are load-bearing, and each was a failing link first:

1. **The host archive is searched after the engine archive.** The engine's
   unresolved `w2c_env_*` imports are what pull the host's import
   implementations and stubs out of `libwebloxhost.a`; with the host first they
   stay undefined.
2. **`-lm` follows the engine archive.** `--as-needed` drops a libm seen
   earlier, and `WC_0.o` needs `floorf`.
3. **`weblox_instance` is defined in `src/mem.c`, not `main.c`.** The archive
   references it, and a consumer must not have to define a global the library
   owns.

Verified on Linux: a consumer that includes `<weblox/prepare.h>` and links
through `pkg-config` alone produces a 366,897,576 B binary with no dynamic
engine dependency, and it runs. CI checks the same package without the link —
installed headers compile, and `weblox.pc` must name both archives, engine
first — because the runners build SDL3 and curl from source and their static
archives need their own dependencies resolved.

### Packaging is verified on all three platforms

Run `46741730868` (`027341d`) is green on every leg. Job wall clock, the macOS
number including a 5-minute runner queue:

| Leg | Job | `host-<platform>.tar.zst` | `weblox-<platform>.tar.zst` |
| --- | --- | --- | --- |
| linux-x64 | 3 m 26 s | 236,507 B | 98,911,458 B |
| windows-x64 | 6 m 07 s | 249,707 B | 100,509,135 B |
| macos-arm64 | 7 m 23 s | 225,832 B | 131,847,934 B |

Each leg configures, builds, runs `ctest`, installs, packages, and checks the
installed headers against the `.pc` before uploading. The artifacts are
workflow artifacts; nothing was published.

That was the pre-Dawn package. The Dawn + GUI run is `47535516860` (`f03e0ec`,
2026-12-05), green on all three legs:

| Leg | SDK | `weblox-*.tar.zst` |
| --- | ---: | ---: |
| linux-x64 | 5,291,852 B | 139,285,135 B |
| windows-x64 | 9,997,260 B | 147,413,472 B |
| macos-arm64 | 1,984,405 B | 130,173,567 B |

The same run also produced `.zip` copies (188,842,229 / 201,682,345 /
180,618,915 B); they are no longer published.

The exact Linux tarball was extracted under `/tmp`, run from `/tmp` with place
1818, and exited 0 after 20 s: `EXPERIENCE JOINED`, `[gpu] shaders=84
pipelines=15 command_buffers=15 draws=404 presents=15`. The bundle's `ldd`
resolves only Dawn, `libssl` and `libcrypto` from itself. The Windows SDK
includes `webgpu_dawn.dll`, `dxcompiler.dll`, `dxil.dll` and the four VC++
runtime DLLs in `lib/`; the macOS package is ad-hoc re-signed after
`install_name_tool` and passes `codesign --verify`.

### Reported Windows run (2026-12-05)

A report from a Windows machine running `weblox.exe` out of a local
`host-aef\build` tree (not the packaged tarball; Windows version, GPU and
driver unknown) shows two dynamic loads failing while the client still works
(excerpt of the reported output):

```
Error: DynamicLib.Open: d3dcompiler_47.dll Windows Error: 87
    at EnsureFXC (native-dawn ... PlatformFunctions.cpp:119)
Warning: Couldn't load Vulkan: DynamicLib.Open: vulkan-1.dll Windows Error: 87
    at operator () (native-dawn ... BackendVk.cpp:368)
Warning: Forcing toggle "use_d3d12_render_pass" to 0 when it was 1
[gpu] WebGPU instance/adapter/device ready (handle=1)
[gpu] surface created
[window] SDL3 GLES window 1280x720 ready
[wt] QUIC backend (ngtcp2 + nghttp3 + TLS required) not implemented
SMOKE_OK mem=4294967296
BENCH startup_ms=2027 preinit_ms=2011 instantiate_ms=15
```

Both failures are libraries Dawn loads **by name at runtime**:
`d3dcompiler_47.dll` ships with Windows and `vulkan-1.dll` comes with the GPU
driver. Neither is shipped by this project, so bundling or statically linking
our own dependencies cannot change either line. D3D12 still came up and the
smoke test passed at 2.0 s startup; the Vulkan line only means Dawn did not use
that backend. Not reproduced here. The same build reports no QUIC backend — see
`docs/CI.md` for the Windows WebTransport TLS configure line.

### What is still open

- **Third-party libraries are the consumer's.** `weblox.pc` names SDL3, curl,
  ngtcp2, nghttp3 and OpenSSL but neither bundles nor locates them. Without
  them on the default search path the link fails rather than falling back.
- **The pre-linked binary finds `data/meta.json` beside itself.** `vfs.c`
  checks the executable's directory first, then `../share/weblox/data`, then
  the working directory; `WC_META` still overrides all of them. The bundle
  keeps `data/meta.json` next to the executable, so any cwd works.
- **A dispatch with `publish=true` publishes.** `build-host`'s final job
  attaches the SDK and runnable archives to the pinned engine Release; it never
  creates one, and a dispatch without `publish` only uploads workflow
  artifacts. Host archives are replaceable (`--clobber`), engine archives are
  not.

`host-smoke` is still the portability gate, and it now links the same library
the package ships, so the split is covered on all three platforms by every
push.

## Import status (pinned `1ef`)

All 110 imports that were generated stubs now have definitions: 57 GPU names
forward to `webgpu_dispatch()`, 12 text-input hooks keep a native state machine,
9 WebSocket hooks use libcurl's `curl_ws_*`, 4 time/zone hooks use C11 plus
small `_WIN32` shims, and 28 assorted hooks (including the two scalar GPU hooks)
have their individual behaviours.
The details and remaining WebGPU handle-table caveat are in
`docs/IMPORTS.md`; `tools/implemented.txt` is the list.

## Port order, when the time comes

1. package the existing host (above) — no new features, just a linkable shape;
2. verify a consumer can link `host.a` + `engine.a` with `weblox.pc`;
3. port `web_audio.c` / `web_video.c` only after proving the engine calls them
   on the native path, and re-derive the behavior from the pinned
   `WebClient.js` (plus Chromium/Blink where the JS delegates to the platform);
   Pluto is `f807`, Windows-only, and must not be copied 1:1;
4. `web_games_api.c` / `web_ipc.c` are join/telemetry plumbing; confirm against
   the JS loader before porting;
5. the executor stays out of the public release.
