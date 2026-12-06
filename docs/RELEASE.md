# Release plan

One release stream. The host is rebuilt whenever the engine pin moves, so it has
no version and no tag of its own: its archives are attached to the engine
Release, and `meta.json` records the commit they were built from.

| Tag | Driven by | Contents |
| --- | --- | --- |
| `version-<clientVersionUpload>-RobloxWebClient` | Roblox shipping a new web client | engine static lib + `WC.h`, then `host-<platform>.tar.zst` and `weblox-<platform>.tar.zst` built against it |

There is no `weblox-vX.Y.Z`. A host-only fix (a bug that is not an engine move)
replaces `host-<platform>.tar.zst` and `weblox-<platform>.tar.zst` on the same
engine tag; the `host.commit` in the new `meta.json` is what tells the two
builds apart. `weblox --version` prints the same commit.

> **Build scope.** `1ef` appears in older findings as the then-current example
> only. The engine stream moves with every client update; a host package names
> whichever engine it was built against, and its counts are not reusable across
> pins.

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
  meta.json                  # commit, engine pin and toolchain

weblox-linux-x64.tar.zst
  weblox-linux-x64/
    weblox                   # WebGPU + GUI SDL3, rpath $ORIGIN
    libwebgpu_dawn.so        # Linux/macOS
    # Windows: weblox.exe + webgpu_dawn.dll, dxcompiler.dll, dxil.dll,
    #          msvcp140*.dll, vcruntime140*.dll
    data/meta.json           # found beside the executable
    meta.json
```

Both host archives are `.tar.zst` only. Zip was dropped once the next step after
extracting a client became a terminal command, and it is 34–39% larger for the
same contents (measured run `47535516860`, README).

> **Measured 2026-12-05:** every engine archive (`79ed5670…` and its
> predecessor `3de3e78f…`) contains exactly those two files. No published
> engine archive carries a `meta.json`, so the
> engine side of the "record the toolchain" rule below is still not implemented:
> the compiler appears only in the run log, and it is not pinned
> ([`docs/ENGINE.md`](ENGINE.md#the-toolchain-is-not-pinned)). The host side is.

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

`Version:` in `weblox.pc` is the **numeric client version** (`0.749.0.7491426`
today, `CLIENT_VERSION` in `deps/pins.env`), not a host version. A packager
needs a comparable number, and the client version is the only one that is real.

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
2. host on Linux, locally      against the .a  → iterate until robust
3. push host                   host-smoke ×3   → proves link + run on all OSes
4. build-engine, opt=O3, force all platforms   → release engine libs
5. build-host, opt=O3          all platforms   → host SDK + runnable bundles
6. build-host, publish=true    one dispatch    → attaches both to the engine tag
```

Step 6 only works once the engine Release for the pinned `WASM_VERSION` exists.
The job refuses to create one, and it checks every archive's `meta.json` against
that pin before uploading.

Downloading a host means extracting one archive and running the executable:
`./weblox-linux-x64/weblox`, `weblox-windows-x64/weblox.exe`, or
`weblox-macos-arm64/weblox`. The bundle carries its shared libraries and
`data/meta.json`; no installer, prefix or environment variable is involved.

The macOS bundle is ad-hoc signed, not notarized, so Gatekeeper blocks a
double-click on a downloaded copy. Run
`xattr -dr com.apple.quarantine weblox-macos-arm64` once after extracting (or
right-click → Open).

Steps 1 and 4 are the same workflow at different `opt`. O0 exists so the loop
during development is minutes, not two hours; O3 is only ever for something
someone will download.

Step 3 is the gate that matters: a host that compiles is not a host that runs.
`host-smoke` must print `SMOKE_OK` on Linux, Windows and macOS before step 4.

## Rules

- **Engine assets are immutable.** Once an `engine-*` archive is published, its
  bytes never change: its SHA-256 is pinned in `deps/pins.env`, and a mismatch
  breaks every consumer's configure. Rebuilds go to a new client version.
- **Host assets are replaceable.** Nothing pins `host-*` or `weblox-*`; the
  publish job uploads them with `--clobber` on purpose. A replacement must come
  from a clean tree (`host.dirty` is 0) and must name the same engine pin as the
  tag it lands on.
- **One release per client version.** If Roblox ships twice in a week, that is
  two engine releases, not an edit to the first.
- **Record the toolchain** in `meta.json` — clang version, `opt`, the commit and
  the engine asset hash. Codegen differs between compiler releases; without it
  "rebuild and diff" is not reproducible. The engine archives still do not carry
  this record; see the measured note above.
- **The executor is never in these releases.** It is a separate private build
  that consumes the host and engine libraries.
- **The engine is not ours to license.** `LICENSE` covers the host sources;
  `NOTICE` states that the engine archives and `WC.h` are Roblox's.

## Current state

- Branch `main` (formerly `host-c`) restored and building; `host-smoke` runs
  on Linux, Windows and macOS against the pinned O3 archives. It tests the
  built tree; `build-host` now also extracts each packaged tarball and runs
  `weblox --self-test` from `/` on all three legs, so the package itself is
  exercised.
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
  `.github/workflows/build-host.yml` produces `host-<platform>.tar.zst` and
  `weblox-<platform>.tar.zst`; a dispatch with `publish=true` attaches them to
  the engine tag. As of 2026-12-05 no host archive has been published. See
  `docs/HOST-PARITY.md`.
