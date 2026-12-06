# Dawn: prebuilt, not built here

## Decision

Dawn is not compiled in CI. The host links the pinned **`native-dawn` v0.1.6**
prebuilt, which is Google's Dawn packaged as C libraries by
[`monteslu/native-dawn`](https://github.com/monteslu/native-dawn/releases/tag/v0.1.6).
The prebuilt was available before the six from-source attempts, and it is the
library `webgpu_init()` and `webgpu_create_surface()` were verified against on
Linux x64.

`cmake/Dependencies.cmake` downloads the platform archive, verifies its SHA-256,
checks the `version`, `target` and `dawn` fields in its `build.json`, and links
it. `WEBLOX_DAWN_PREBUILT=OFF` keeps the old no-op WebGPU path. Explicit
`WEBLOX_DAWN_INCLUDE_DIR` and `WEBLOX_DAWN_LIBRARY` still take precedence.

The from-source workflow `.github/workflows/build-dawn.yml` was deleted. It
installed depot_tools, checked out Dawn, ran `gclient sync`, and built
`webgpu_dawn_shared` via GN/Ninja.

## Pinned archives

All six archives are release assets of `native-dawn` v0.1.6. Each contains
`include/webgpu/webgpu.h`, `include/dawn/webgpu.h`, `build.json`, and the
platform library.

| Target | Asset | Bytes | SHA-256 |
| --- | --- | ---: | --- |
| linux-x64 | `native-dawn-v0.1.6-linux-x64.tar.gz` | 7,647,914 | `73bb1bb8b382df444c4586158b2f40f2a2f2a33c272e01624e25b43f0fcdaffb` |
| linux-arm64 | `native-dawn-v0.1.6-linux-arm64.tar.gz` | 7,552,807 | `5a218694e697db444308c74bf74738c0f262be5035f72a03c01d118c191c9d09` |
| darwin-arm64 | `native-dawn-v0.1.6-darwin-arm64.tar.gz` | 2,823,810 | `0ba6621a152041e32ebb75497376520e7e2bc9a3a91e0a9d675d40f93b2aeab4` |
| darwin-x64 | `native-dawn-v0.1.6-darwin-x64.tar.gz` | 3,200,748 | `c55e54a0afcbb3a2b1cd676d8c1511c8213cb561faa8dbd2a15271d41adeaee3` |
| win32-x64 | `native-dawn-v0.1.6-win32-x64.tar.gz` | 13,411,826 | `c075ce274f4aa04f9c584eafaeecfd57a62fa5b7399e72496813fdbbb6de4800` |
| win32-arm64 | `native-dawn-v0.1.6-win32-arm64.tar.gz` | 13,922,457 | `1ab67191044a4e889cdb89c2c525700dadef67692a744bebebe0fceb3b508c39` |

The npm package `native-dawn@0.1.6` is only a 38,192 B installer wrapper
(SHA-256 `91a953b98fc4a2be01d8b9bca7fdacfd0368dc0b4ba84151e1d07c4da6beae18`).
The real binaries are the GitHub release assets above.

`build.json` for the extracted Linux archive is:

```json
{
  "version": "0.1.6",
  "target": "linux-x64",
  "dawn": "1e975e28f98a0285e44150a7f64b3bb89f27c719"
}
```

That is `DAWN_VERSION` in `deps/pins.env`. CMake refuses an archive whose
`dawn`, `version` or `target` does not match the pins.

## Archive layout

| Host | Library | Runtime note |
| --- | --- | --- |
| Linux | `lib/libwebgpu_dawn.so` | CMake links it through the build-tree rpath |
| macOS | `lib/libwebgpu_dawn.dylib` | CMake links it through the build-tree rpath |
| Windows | `lib/webgpu_dawn.lib` (import library) | all three `bin/*.dll` are copied next to `weblox.exe` |

The Windows prebuilt archive contains `bin/webgpu_dawn.dll`,
`bin/dxcompiler.dll` and `bin/dxil.dll` plus `lib/webgpu_dawn.lib`. CMake
copies every `bin/*.dll` next to `weblox.exe`.

The package also has `lib/cmake/Dawn/` (`dawn::webgpu_dawn`), but the host uses
the explicit include/library paths, because its CMake already treats Dawn as an
optional backend rather than a required package.

## Packaging

`cmake --install` now installs the pinned backend with the host:
`lib/libwebgpu_dawn.so` (Linux), `lib/libwebgpu_dawn.dylib` (macOS), or
`bin/webgpu_dawn.dll` + `bin/dxcompiler.dll` + `bin/dxil.dll` together with
`lib/webgpu_dawn.lib` (Windows). `weblox.pc` adds `-lwebgpu_dawn`, so the
archive's unresolved `wgpu*` references — expected, because a static host
archive does not embed Dawn — resolve from the same prefix.

The runnable binary is installed with `$ORIGIN` (Linux) or `@loader_path`
(macOS) on its rpath, and the bundle keeps the shared library beside the
executable, so no `LD_LIBRARY_PATH` is required. `build-host.yml` builds with
`WEBLOX_DAWN_PREBUILT=ON`; it never turns the backend off for the shipped
binary. `host-smoke.yml` also keeps the default and proves the link and
`SMOKE_OK` on all three platforms.

Measured by `build-host` run `47535516860` (`f03e0ec`, 2026-12-05): the Linux
SDK tarball is 5,291,852 B, the runnable tarball 139,285,135 B and the zip
188,842,229 B. The exact tarball extracted under `/tmp` and run from `/tmp`
(no `WC_META`, repository not the cwd) exits 0 with `EXPERIENCE JOINED` and
`[gpu] shaders=84 pipelines=15 command_buffers=15 draws=404 presents=15` over
20 s. A separate 40 s local run with `WEBLOX_GPU_READBACK=1` reads
`nonblack=954834/954834` on both the engine texture and the acquired surface;
that run then hits the known RSL panic at 30.7 s.

## What the source build cost

The source build was measured six times on 2026-12-02/03. Each duration below is
GitHub's job duration:

| Run | Result | Measured |
| --- | --- | ---: |
| `46971098727` | Compiled 1,391 of 1,403 targets; link failed with duplicate `dawn::AlignedAlloc` / `dawn::AlignedFree` symbols | 22m 12s |
| `46986631882` | Built and linked in 8m 08s; stage failed on the generated `dawn/webgpu.h` path | 25m 14s |
| `46990909145` | Linked and staged, but `libwebgpu_dawn.so` was 469,648 B with 44 exports; the C API had no `WGPU_SHARED_LIBRARY` / `WGPU_IMPLEMENTATION` | 19m 19s |
| `46994481941` | Stage failed because `WGPU_IMPLEMENTATION` was also missing | 25m 00s |
| `46998341758` | Green, but the artifact came from the older `2dc7e645…` pin: tar 2,947,153 B, library 9,939,672 B, 311 exports | 20m 06s |
| `47003210846` | Failed with the new pin before producing an artifact | 13m 43s |

Total measured job time: **2h 05m 34s**. The rest of the afternoon was reruns,
queueing and local verification; the prebuilt existed the whole time.

The only linkable artifact (`46998341758`) was built from the older
`2dc7e645fb7e7d8d10f37bd0e02f622c662e8177` pin and crashed against the
native-dawn headers. No from-source run produced a usable library for
`1e975e28…`.

## Verification

The prebuilt was extracted at `/tmp/native-dawn`:

- `linux-x64.tar.gz`: 7,647,914 B, SHA-256
  `73bb1bb8b382df444c4586158b2f40f2a2f2a33c272e01624e25b43f0fcdaffb`
- `lib/libwebgpu_dawn.so`: 16,934,144 B, 361 exported text symbols
- `include/webgpu/webgpu.h`: 1,686 B forwarding header

A host run against it exits 0. `webgpu_init()` creates the instance, adapter
and device; `webgpu_create_surface()` succeeds; and the SDL3 window is
1280x720. In this 2026-12-05 measurement the flag was
`FFlagWasmPreferWebGPU=False` (the host default at the time), the engine
reached `launchUGCGame` and `initialize` returned 0, but it drew nothing:
`[gl] draws=0 clears=0 last_fbo=0 draw_fbo=0`, `first_frame_ms=0`, and
`turns=71`. With `WC_SETTINGS` overriding the flag to `True`,
`first_frame_ms=3`, but `draws=0`; this prebuilt removed the old `Mode 4`
failure but did not produce a WebGPU draw. Later builds did: since
2026-12-06 the host defaults to WebGPU when Dawn is linked and a joined place
1818 run presents the world (see [`RENDERING.md`](RENDERING.md)). `present_us_median=15,608–16,342`
measures the blank present path, not a rendered frame. The
`emscripten_webgpu_get_device` import is never called, so the pipelines are
not exercised by the engine. At that time this was an engine-side blocker,
not a Dawn-link failure. **Superseded 2026-12-05:** the 0.749 host does reach
a WebGPU draw and a visible frame; see
[`RENDERING.md`](RENDERING.md#webgpu-renders-a-visible-frame-2026-12-05).

The exit path logs `[fib] wasm trap Call stack exhausted (10)` after
`[exit] freeing instance`; the process still exits 0.
