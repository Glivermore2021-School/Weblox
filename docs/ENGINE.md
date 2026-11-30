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
| `engine-<platform>-static-<opt>.tar.zst` | **the supported shape**: `.a`/`.lib` + `WC.h` |
| `generated-c.tar.zst` | `WC*.c`, `WC.h`, `WC-impl.h` — source mode and rebuilds |
| `WC.h` | the header alone |

The opt level is part of the asset name. Without it, a rebuild at a different
`opt` silently replaces an asset whose SHA-256 is pinned in `deps/pins.env`,
and every consumer fails hash verification. That happened once; the naming rule
is the fix.

**Static only.** No `.so`, `.dylib` or `.dll` is produced or shipped. A static
archive has no export table, so the PE 65,535-symbol ceiling does not exist and
there is no import library or DLL search path to get wrong. See
[`ENGINE-ARTIFACTS.md`](ENGINE-ARTIFACTS.md).

Measured: a linux-x64 static link has **no** engine dependency, bakes in
170,846 `w2c_WebClient_*` symbols, and passes the smoke test. The pinned O3
executable is **296,473,616 bytes**; the O0 development build was 962 MB,
because unoptimised generated C plus whole-archive is ~1.1 GB of object code.

## How it is built

Generation runs once per client version and is cached as a Release asset, not
repeated per platform. `generate-c.yml` builds the generator from
`tools/wasm2c/CMakeLists.txt`: FetchContent downloads the pinned **WABT release
tarball** (`WABT_VERSION` + `WABT_SOURCE_SHA256`, the same 1.0.42 tarball as
`deps/wabt/`), `PATCH_COMMAND` applies `tools/patches/*.patch`, and only
`wasm2c` is built. It then translates `WebClient.wasm` and checks the generated
`WC.h` against `WC_H_SHA256`. If the asset already exists the job is a no-op;
`build-engine.yml` calls it as `needs:` before the matrix. Locally,
`tools/gen_engine.sh <WebClient.wasm>` is the same path.

Measured on a Linux x86-64 dev machine: generator build **39 s**, translation
**47 s**, 32 TUs, ~2.3 GB, and the generated `WC.h` is byte-identical to the
pin (`d44188d6…`). The 93 s generation figure elsewhere in these docs is from
the slower machine that produced the published bundle; the invocation is the
same.

Per translation unit:

```
clang -w -O3 -DWASM_RT_MAX_CALL_STACK_DEPTH=4096 -fno-stack-protector -pipe \
      -ivfsoverlay <overlay> -I<generated> -Ideps/wabt -Isimde [-fPIC] -c WC_<n>.c
```

The 32 translation units are compiled in parallel (`nproc`, capped at 3 on
macOS because its runners have 7 GB). Then one archive step per platform:

| OS | Link |
| --- | --- |
| Linux | `llvm-ar rcs libwebloxengine.a *.o` |
| macOS | `llvm-ar rcs libwebloxengine.a *.o` |
| Windows | `llvm-ar rcs webloxengine.lib *.o` |

**Atomic symbols.** The old `f807` `WC-impl.h` contains no-op wait/notify
stubs; `tools/make_overlay.py` substitutes a corrected copy at compile time.
The new `1ef` header declares `wasm_rt_atomic_*`, and `src/atomics.c`
implements them, so the new bundle needs no atomic redirect; the overlay still
provides `--trap-trace`. No released header is ever edited, and every platform
gets identical code.

## Symbol surface, and the Windows ceiling

The old shared `engine-linux-x64.so` exported 169,886 `w2c_WebClient_f*`
functions, 31 `wasm_rt_*` and 7 `wasm2c_WebClient_*`. Those numbers are kept as
history.

**PE has a hard export limit** — measured:

```
lld-link: error: too many exported symbols (got 66000, max 65535)
```

65,535 is hard, and the module has 169,886 functions, so exporting everything in
a DLL is impossible. That is why the shared path needed a curated `.def` and
why it is gone: a static `.lib` has no export table at all. Nothing in the
supported build depends on a symbol being reachable through an export table.

## Build cost

Serial baseline, O3, three legs in parallel — total wall clock **118 m 53 s**:

| Leg | Duration |
| --- | --- |
| macos-arm64 (3 vCPU M1) | 78 m 39 s |
| linux-x64 (4 vCPU) | 91 m 31 s |
| windows-x64 (4 vCPU) | 118 m 40 s |

The compile loop is now parallel. The `f807` O3 run (`46337305984`) measured
**53 m 16 s** on linux-x64, **53 m 03 s** on macos-arm64 and **1 h 05 m 54 s**
on windows-x64 — total wall clock **65 m 54 s**. The parallel O0 run took
**21 m 06 s**.

The `1ef` O3 run (`46357319020`, same 32 TUs) took **2 h 25 m 08 s** on
linux-x64, **4 h 11 m 02 s** on macos-arm64 and **1 h 17 m 20 s** on
windows-x64 — total wall clock **4 h 11 m 13 s**, with macOS the critical path.

**Why, unknown.** The `1ef` bundle is larger (generated C ~2.3 GB; wasm
102,268,042 B), but growth is 4.7x on macOS, 2.7x on Linux and 1.2x on Windows
against the same 32 translation units, and input size does not explain that
spread. That run had no per-TU timing.

The O0 run (46494254684, commit `7d7dc20`) is the first with it. Linux took
**17 m 05 s**, Windows **16 m 55 s**; macOS was cancelled after 15 m 01 s before
any step (runner acquisition). `WC_0.c` was the slowest unit at **174 s** on
Linux and **158 s** on Windows; the Linux job spent **2,231 CPU-seconds** on 35
objects, so its four-job floor is `max(174, 2231/4 ≈ 558 s)` — O0 is balanced,
not one-TU-bound. Each platform uploads `timings-<platform>` with
`<seconds> <bytes> <file>` lines. The O3 run is the one that has to explain the
4 h 11 m critical path; read that artifact before pinning the next client
update. These O3 archives are now pinned in `deps/pins.env`.

## Linking on macOS

The `1ef` archive puts ~370 MB of arm64 code into one `__TEXT`:

| Section | Size |
| --- | --- |
| `__TEXT` | `0x16ab0000` = 380,043,264 B |
| `__text` | `0x16147848` = 370,444,360 B |

arm64 `b`/`bl` reach ±128 MB (134,217,728), so a Mach-O image this size cannot
encode its own calls and the linker must insert branch islands or thunks.
Measured on `macos-26-arm64`:

| Linker | Result |
| --- | --- |
| Apple ld-prime (default) | fails: `fixup error (kind=arm64_b26)` at `_main`+0x34, `displacement=370445196` (run 46439081510) |
| `ld64.lld --slop_scale=100` | fails: `createThunk: FIXME: thunk range overrun` (run 46448289779) |
| `ld64.lld --slop_scale=32768` | fails the same way (run 46474528579, lld 23.1.6) |
| `ld64.lld --slop_scale=4000000` | **links; smoke passes** (run 46476201055, job 3 m 42 s) |
| `-ld_classic` | still linking after 28 min; removed in Xcode 27 |

LLD's `--slop_scale` counts thunks of 12 B, and in 23.1.6 it is **not
padding**: `TextOutputSection::finalize` uses `slopScale * 12` only as the
reserve it compares with the next input section's end before deferring a
thunk, while `createThunk` appends to the end of the section and aborts once
that end is more than 128 MB past the call site. The largest input section in
the pinned archive is **27,242,984 B**, so 32768 (393 KB) was two orders of
magnitude short; 4,000,000 (48 MB) covers a full section step. LLD's default
is **256**. The host objects link before the archive, which puts `_main` early
and makes the 370 MB jump a *forward* branch — the case the budget exists for.

A macOS link attempt is cheap: the leg downloads the pinned archive and links,
so job 1,419,622,611,167 took **2 m 19 s**. The 4 h figure above is the engine
compile, not the link.

The wait is the cost. That run was created at 15:15:54 and the macOS job only
started at 15:41:33: **25 m 39 s of `macos-latest` queueing** before a 2 m 19 s
link. Budget ~30 min wall clock per macOS answer and do not treat the link as
the bottleneck.

Worse, a queued macOS job can die before it starts. Run 46462624951 queued job
`142002685353` at 16:30:16 with an empty `runner_name` and zero steps, then
cancelled it at 16:45:16 — **15 m 00 s, no code involved**. GitHub's 15-minute
runner-acquisition timeout is the cause: the assigned arm64 machine never comes
online, so the job is re-queued and cancelled, and a re-run usually gets a
working machine (`actions/runner-images#15291`). That is why macOS lives in
`host-smoke-macos.yml` instead of the `host-smoke` matrix: an acquisition
failure must not read as a code regression on Linux or Windows. Retry a
cancelled macOS job with `gh run rerun <run-id> --failed`. The split stays
even though the leg is green with the new reserve: the queue failure is
independent of the link.

**Long term.** Upstream is replacing fixed slop with a multipass island/thunk
planner ([RFC, 2026-10-15](https://discourse.llvm.org/t/lld-mach-o-rfc-a-flexible-multipass-algorithm-for-branch-range-extension/92527));
PR #193372 already removes the slop reservation and reports `no more space for
a new thunk`. Expect `--slop_scale` to move or disappear, so re-measure this
section on an LLVM upgrade. If macOS ever has to link without a cooperating
linker, the durable answer is to partition the image so no `__TEXT` exceeds
128 MB (several dylibs), which is the standard relocation-overflow mitigation.

## Updating to a new client build

Follow [`ENGINE-UPDATE.md`](ENGINE-UPDATE.md) — it is the checklist, including
the import audit, the pin bump, the generator step and the three-platform gate.
The short version:

1. resolve `clientVersionUpload` from `/client-version/WebClientApp`
2. download the wasm and JS; record size and SHA-256
3. audit imports with `tools/wasm_imports.py` and read `WebClient.js`
4. regenerate the C with a recorded `wasm2c` version
5. update every pin in one commit
6. build the engine at O3 on all three platforms
7. re-check the 19 named exports (there are no `f<number>` hooks)
8. run `host-smoke` (Linux, Windows) and `host-smoke-macos`; all three legs
   must pass, re-running the macOS job if it is cancelled before it starts

## Resolved questions

- **Generator.** The retired `f807` shared bundle's generator is unknown. The
  `1ef` bundle is WABT **1.0.42** plus `tools/patches/0001..0003`, built by
  FetchContent from the same 1.0.42 release tarball vendored in `deps/wabt/`.
  Do not mix generator and runtime versions.
- **Imports.** The old `f807` `WC.h` misses 63 imports. The new `1ef` `WC.h`
  declares **336 of 342** and has **0 missing**, including the 61-import WebGPU
  surface and the two web-client hooks. The pinned O3 archives are the `1ef`
  build — the linux archive's `include/WC.h` hashes to `d44188d6…` — so the
  shipped engine has that surface. See
  [`ENGINE-SOURCE.md`](ENGINE-SOURCE.md) and
  [`ENGINE-PRIOR-ART.md`](ENGINE-PRIOR-ART.md).
