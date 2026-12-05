# Release plan

Two release streams, because two different things dictate their versions.

| Stream | Tag | Driven by | Contents |
| --- | --- | --- | --- |
| **Engine** | `version-<clientVersionUpload>-RobloxWebClient` | Roblox shipping a new web client | engine static lib + `WC.h` |
| **Host** | `weblox-vX.Y.Z` | your commits | host static lib, headers, pkg-config, pre-linked binary |

They are separate on purpose. The engine version is not yours to choose; the
host version is. A host release records the exact engine version it was built
and tested against in its `meta.json`, so the pairing is never ambiguous.

> **Build scope.** `1ef` appears here as the current example only. The engine
> stream moves with every client update; a host package names whichever engine
> it was built against, and its counts are not reusable across pins.

## Artifacts, per platform

```
engine-linux-x64-static-o3.tar.zst
  include/WC.h
  lib/libwebloxengine.a      # webloxengine.lib on Windows

host-linux-x64.tar.zst
  include/weblox/*.h
  lib/libwebloxhost.a
  lib/libwebgpu_dawn.so      # the pinned backend; webgpu_dawn.lib on Windows
  # Windows also: webgpu_dawn.dll, dxcompiler.dll, dxil.dll,
  #               msvcp140*.dll, vcruntime140*.dll
  lib/pkgconfig/weblox.pc    # prints the full, correct link line
  meta.json                  # engine version it was built against

weblox-linux-x64.tar.zst     # also published as .zip
  weblox-linux-x64/
    weblox                   # WebGPU + GUI SDL3, rpath $ORIGIN
    libwebgpu_dawn.so        # Linux/macOS
    # Windows: weblox.exe + webgpu_dawn.dll, dxcompiler.dll, dxil.dll,
    #          msvcp140*.dll, vcruntime140*.dll
    data/meta.json           # found beside the executable
    meta.json
```

> **Measured 2026-12-05:** the engine archive (`3de3e78f…`) contains exactly
> those two files. No published engine archive carries a `meta.json`, so the
> "record the toolchain" rule below is not implemented yet: the compiler
> appears only in the run log, and it is not pinned
> ([`docs/ENGINE.md`](ENGINE.md#the-toolchain-is-not-pinned)).

macOS swaps `.a` for `.a` + conventions (`libwebloxengine.a`, `.dylib` dropped),
Windows uses `webloxengine.lib` / `webloxhost.lib`. **The engine and host
archives are static only** — no shared versions of them are shipped. Dawn is
the one shared runtime, because the pinned backend is a shared library. The
static host removes the PE 65,535-export ceiling and makes the consumer's link
line the only interface.

`weblox.pc` is not optional decoration. A consumer linking
`host.a` + `engine.a` needs both archives force-loaded, in that order, with the
platform libraries after them:

```
Libs: -L${libdir} -Wl,--whole-archive ${libdir}/libwebloxengine.a \
      -Wl,--no-whole-archive -Wl,--whole-archive ${libdir}/libwebloxhost.a \
      -Wl,--no-whole-archive -lSDL3 -lcurl -lngtcp2 -lnghttp3 \
      -lngtcp2_crypto_ossl -lssl -lcrypto -lpthread -lm -ldl
```

This is the line `cmake/weblox.pc.in` generates for a Linux build with every
backend linked; the macOS and Windows forms differ (`-force_load`,
`/WHOLEARCHIVE:`), and a configure that skipped a backend omits its library.
The order is load-bearing: the engine is refused as a normal archive because it
reaches its own code through function tables, and the host is searched after it
so its import stubs answer the engine's unresolved imports. Without the file,
"static library" means "wall of undefined symbols".

## Required dependencies

Not optional for a working client, only optional at configure time for
bisecting:

| Dependency | For |
| --- | --- |
| SDL3 | window, input, GL context |
| libcurl | HTTP, asset fetch |
| ngtcp2 + nghttp3 | QUIC / HTTP/3, i.e. the WebTransport transport |
| Dawn | WebGPU rendering path |
| yyjson, minicoro | join-reply JSON, fibers |

## Build order

```
1. build-engine, opt=O0        all platforms   → static engine libs
2. host on Linux, locally       against the .a  → iterate until robust
3. push host                    host-smoke ×3   → proves link + run on all OSes
4. build-engine, opt=O3, force  all platforms   → release engine libs
5. build-host, opt=O3           all platforms   → host SDK + runnable bundles
6. tag weblox-vX.Y.Z            → build-host publishes all three per platform
```

Downloading a host release means extracting one archive and running the
executable: `./weblox-linux-x64/weblox`, `weblox-windows-x64/weblox.exe`, or
`weblox-macos-arm64/weblox`. The bundle carries its shared libraries and
`data/meta.json`; no installer, prefix or environment variable is involved.

Steps 1 and 4 are the same workflow at different `opt`. O0 exists so the loop
during development is minutes, not two hours; O3 is only ever for something
someone will download.

Step 3 is the gate that matters: a host that compiles is not a host that runs.
`host-smoke` must print `SMOKE_OK` on Linux, Windows and macOS before step 4.

## Rules

- **Never overwrite a published asset.** Rebuild `--clobber` only while a
  release is still in development, and update the hash in `deps/pins.env` in the
  same commit when you do.
- **One release per client version.** If Roblox ships twice in a week, that is
  two engine releases, not an edit to the first.
- **Record the toolchain** in `meta.json` — clang version, `opt`, `wasm2c`
  version. Codegen differs between compiler releases; without it "rebuild and
  diff" is not reproducible.
- **The executor is never in these releases.** It is a separate private build
  that consumes the host and engine libraries.

## Current state

- Branch `main` (formerly `host-c`) restored and building; `host-smoke` green on Linux and macOS.
- `build-engine.yml` is **static only** and publishes
  `engine-<platform>-static-<opt>.tar.zst`; the host pins the O3 archive.
- The switch is complete: static SHAs are pinned in `deps/pins.env`, a
  linux-x64 link produces a binary with no engine dependency and a passing
  smoke test, and `host-smoke` no longer compiles the engine on Windows.
- `opt` still defaults to `O0` in the workflow, but the **O3 set is published
  and pinned**. The `1ef` build (`46357319020`) took 2 h 25 m (linux),
  4 h 11 m (macOS) and 1 h 17 m (Windows), 4 h 11 m wall clock — much slower
  than the `f807` set (`46337305984`: 53 m / 53 m / 1 h 06 m) for reasons not
  yet measured. The O0 linux-x64 executable is 962 MB; O3 is the shipping
  artifact.
- **Static only.** The shared linkage is a legacy path scheduled for removal;
  no release ships a `.so`, `.dylib` or `.dll`. See
  `docs/ENGINE-ARTIFACTS.md`.
- **`build-host` packages and publishes the host.** `cmake --install` writes
  `libwebloxhost.a`, the headers, `weblox.pc`, Dawn's library and `meta.json`.
  `.github/workflows/build-host.yml` produces `host-<platform>.tar.zst` plus
  `weblox-<platform>.tar.zst` and `.zip`; pushing a `weblox-vX.Y.Z` tag
  publishes them to that Release. The bundle is built with Dawn and GUI SDL3,
  and Linux is additionally verified end to end with a consumer link through
  `pkg-config`. See `docs/HOST-PARITY.md`.
