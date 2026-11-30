# The engine block

The engine is the official Roblox WebClient compiled from WebAssembly to C by
`wasm2c`, then to a native library. The host links it and never edits it.

Everything here is addressed by **`version-<clientVersionUpload>-RobloxWebClient`**
— the exact upstream client build. A library and the wasm it came from can
therefore never drift apart.

## Where the wasm comes from

```
https://setup.rbxcdn.com/webclient/version-<clientVersionUpload>-RobloxWebClient/WebClient.wasm
```

`<clientVersionUpload>` is resolved once, by hand, and pinned in
`deps/pins.env` as `WASM_VERSION`:

```
https://clientsettings.roblox.com/v2/client-version/WebClientApp
```

Verified for the current pin:

| Field | Value |
| --- | --- |
| `clientVersionUpload` | `version-1ef59424f70d4932` |
| client version | `0.748.0.7481526` |
| wasm size | 102,268,042 bytes |
| wasm SHA-256 | `be370a4446dcfce62635f7e6d271526b15e2099507fb7250b2d3360eacd4a61f` |

Two traps, both verified:

- **`WindowsPlayer` is the wrong endpoint.** Same client version, different
  upload hash (`version-2c6fd5e09aaf4cfa`), and both `WebClient.wasm` and
  `InExperience.rbxm` return **403** on it.
- **`play.roblox.com` HTML contains no version.** It is resolved at runtime by
  the page's own loader. Do not scrape it.

## Release assets

One Release per client version, tagged exactly `WASM_VERSION`:

| Asset | What |
| --- | --- |
| `engine-<platform>-static.tar.zst` | **the current target**: `.a`/`.lib` + `WC.h` |
| `engine-linux-x64.tar.zst` | `.so` + `WC.h` (legacy, shared) |
| `engine-macos-arm64.tar.zst` | `.dylib` + `WC.h` (legacy, shared) |
| `engine-windows-x64.tar.zst` | `.dll` + `.lib` + `WC.h` (legacy, shared) |

The host links the static archive by default (`WEBLOX_ENGINE_LINKAGE=static`).
The builder only produces `-static`; the legacy shared assets remain published
solely for `-DWEBLOX_ENGINE_LINKAGE=shared`, and the suffix names the linkage so
the two can never be confused.

Measured: a linux-x64 static link has **no** engine dependency, bakes in
170,846 `w2c_WebClient_*` symbols, and passes the smoke test. At `O0` that
executable is 962 MB, because unoptimised generated C plus whole-archive is
~1.1 GB of object code. Publish an `O3` set before shipping to users.
| `engine-linux-x64-debug.tar.zst` | Linux build with trap-site tracing |
| `generated-c.tar.zst` | `WC*.c`, `WC.h`, `WC-impl.h` — source mode and rebuilds |
| `WC.h` | the header alone |

`build-engine.yml` publishes these. It is `workflow_dispatch`-only (plus a push
trigger on its own file), with inputs `opt` (default `O3`), `force` and `debug`.

## How it is built

The workflow does **not** run `wasm2c`. It downloads the pinned
`generated-c.tar.zst`, verifies it, and compiles it — generation happens once
and is cached as an asset, not repeated per platform.

Per translation unit:

```
clang -w -O3 -DWASM_RT_MAX_CALL_STACK_DEPTH=4096 -fno-stack-protector -pipe \
      -ivfsoverlay <overlay> -I<generated> -Ideps/wabt -Isimde [-fPIC] -c WC_<n>.c
```

Link per platform:

| OS | Link |
| --- | --- |
| Linux | `-shared ... -lm -lpthread` (exports everything by default) |
| macOS | `-dynamiclib -Wl,-undefined,dynamic_lookup` |
| Windows | `-shared -fuse-ld=lld -Wl,-FORCE -Wl,-DEF:<exports>` + `-IMPLIB:` |

**Patches ride a clang VFS overlay.** The published `WC-impl.h` contains no-op
atomic wait/notify stubs; `tools/make_overlay.py` substitutes a corrected copy
at compile time. No released header is ever edited, and every platform gets
identical code.

## Symbol surface, and the Windows ceiling

`engine-linux-x64.so` exports 169,886 `w2c_WebClient_f*` functions, 31
`wasm_rt_*` and 7 `wasm2c_WebClient_*`. ELF and Mach-O have no practical export
limit, so "everything" is exported by default.

**PE does have one.** Measured:

```
lld-link: error: too many exported symbols (got 66000, max 65535)
```

65,535 is hard. Consequences:

- Windows must ship a **curated** export list: the `WC.h` API, the 31
  `wasm_rt_*` symbols, and the specific `f<number>` hooks the host calls.
- The current Windows DLL is missing `wasm_rt_*`, which is why Windows builds
  use `WEBLOX_ENGINE_MODE=source`. Adding those 31 names to the `.def` is the
  fix, and it is small.
- A static `.lib` has no export table at all, so it sidesteps the cap entirely.

## Build cost

O3, GitHub-hosted runners, three legs in parallel — total wall clock **118 m
53 s**:

| Leg | Duration |
| --- | --- |
| macos-arm64 (3 vCPU M1) | 78 m 39 s |
| linux-x64 (4 vCPU) | 91 m 31 s |
| windows-x64 (4 vCPU) | 118 m 40 s |

The compile loop is serial, one clang at a time, so these numbers track
single-core speed. Parallelising translation units is the biggest available
win and is not yet done.

## Updating to a new client build

1. resolve `clientVersionUpload` from `/client-version/WebClientApp`
2. download `WebClient.wasm`, record size and SHA-256
3. download the new `WC.h`, update `WC_H_SHA256`
4. re-verify every `f<number>` the host references — **the numbers change**, and
   a stale one still links, silently calling a different function
5. re-check the Luau opcode encoding if the executor is built
6. update `WASM_VERSION` and every `ENGINE_*_SHA256` in the same commit
7. run `build-engine.yml`, then `host-smoke`

Steps 4 and 6 are the ones that fail quietly. Treat them as mandatory.

## Open question

`deps/wabt/` vendors **1.0.42**; the reference engine was generated by `wasm2c`
**1.0.36**. Runtime and generator must agree on the module ABI. Confirm which
version produced `generated-c.tar.zst` before trusting a mixed pair — do not
assume the pin is self-consistent just because it links.
