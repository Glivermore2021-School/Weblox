# Release plan

Two release streams, because two different things dictate their versions.

| Stream | Tag | Driven by | Contents |
| --- | --- | --- | --- |
| **Engine** | `version-<clientVersionUpload>-RobloxWebClient` | Roblox shipping a new web client | engine static lib + `WC.h` |
| **Host** | `weblox-vX.Y.Z` | your commits | host static lib, headers, pkg-config, pre-linked binary |

They are separate on purpose. The engine version is not yours to choose; the
host version is. A host release records the exact engine version it was built
and tested against in its `meta.json`, so the pairing is never ambiguous.

## Artifacts, per platform

```
engine-linux-x64.tar.zst
  include/WC.h
  lib/libwebloxengine.a
  meta.json                  # client version, wasm sha256, ABI, toolchain

host-linux-x64.tar.zst
  include/weblox/*.h
  lib/libwebloxhost.a
  lib/pkgconfig/weblox.pc    # prints the full, correct link line
  meta.json                  # engine version it was built against

weblox-linux-x64.tar.zst
  bin/weblox                 # pre-linked, dependencies inside
```

macOS swaps `.a` for `.a` + conventions (`libwebloxengine.a`, `.dylib` dropped),
Windows uses `webloxengine.lib` / `webloxhost.lib`. **Static only** — no shared
libraries are shipped. That removes the PE 65,535-export ceiling entirely and
makes the consumer's link line the only interface.

`weblox.pc` is not optional decoration. A consumer linking
`host.a` + `engine.a` needs the cycle group and the platform libraries in the
right order:

```
Libs: -Wl,--start-group ${libdir}/libwebloxhost.a ${libdir}/libwebloxengine.a \
      -Wl,--end-group -lSDL3 -lcurl -lngtcp2 -lnghttp3 -lpthread -lm -ldl
```

Without it, "static library" means "wall of undefined symbols".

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
5. build-host, opt=O3           all platforms   → host libs + binaries
6. tag weblox-vX.Y.Z            → host release
```

Steps 1 and 4 are the same workflow at different `opt`. O0 exists so the loop
during development is minutes, not two hours; O3 is only ever for something
someone will download.

Step 3 is the gate that matters: a host that compiles is not a host that runs.
`host-smoke` must print `SMOKE_OK` on all three platforms before step 4.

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

- Branch `host-c` restored and building; `host-smoke` green on Linux and macOS.
- `build-engine.yml` is **static only** and publishes
  `engine-<platform>-static.tar.zst`; the host links that archive by default.
- The switch is complete: static SHAs are pinned in `deps/pins.env`, a
  linux-x64 link produces a binary with no engine dependency and a passing
  smoke test, and `host-smoke` no longer compiles the engine on Windows.
- `opt` still defaults to `O0` while the port settles. That is a **size**
  problem, not a speed one: the measured linux-x64 executable is 962 MB.
  Publish an `O3` set before shipping to users.
- The legacy shared assets stay published for `-DWEBLOX_ENGINE_LINKAGE=shared`
  and can be deleted once nothing needs them.
