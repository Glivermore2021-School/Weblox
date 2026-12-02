# CI

Five GitHub Actions workflows cover the clean C host. Four use only stock
CMake (3.20+), Python 3, `zstd` and a C11 compiler; the macOS leg also needs
`ld64.lld`, and `generate-c.yml` needs a C++17 compiler because WABT is C++.
The fifth, `build-dawn.yml`, is the Chromium-scale Dawn build described under
[Dawn](#dawn) below.

## `host-smoke.yml`

Portability gate for Linux, Windows and macOS. Runs on `workflow_dispatch`,
`workflow_call`, and pushes to `host-c` that touch CMake sources, `cmake/`,
`data/`, `deps/`, `src/`, `tools/`, `.github/actions/` or the workflow itself.
Permissions are read-only and runs for the same ref are serialized without
cancelling a running matrix: new pushes queue instead of killing the current
run.

A three-leg matrix (`fail-fast: false`, `bash` shell) verifies the toolchain,
then runs configure, build and `ctest` as separate steps. The check lives in
`.github/actions/verify-toolchain` and is shared by every leg, so a new tool
requirement is added once; it installs `zstd` only when absent and requires
CMake >= 3.20. The macOS leg passes `install-lld: 'true'` because the static
link needs `ld64.lld`; see [`docs/ENGINE.md`](ENGINE.md#linking-on-macos) for
why. No distro packages are installed for
libraries: `cmake/Dependencies.cmake` builds pinned curl and SDL3 source
tarballs when system packages are unavailable. Each step tees its output into
`ci-logs/`; the logs are uploaded as an artifact on failure. Before configuring,
the job regenerates `data/meta.json` from `data/WebClient.fsindex.txt` and fails
if the committed file differs, so a stale asset size fails the change that made
it stale instead of surfacing at boot. Every leg consumes the same prebuilt
static archive; no leg compiles the engine.
Source mode (`-DWEBLOX_ENGINE_MODE=source`) remains the validation path for
generated-C changes; `WEBLOX_ENGINE_OPT=auto` (the default) gives it O0.
`prebuilt` uses the same option to select `engine-<platform>-static-o0` or
`-static-o3` (auto picks O3), so the 0.749 debug host links the published O0
archive instead of recompiling 2.3 GB of C. Shipped bundles are built at O3 by
`build-engine.yml`. A passing test prints
`SMOKE_OK`. No leg sets `continue-on-error`: a green run means Linux and
Windows passed.

### macOS runner acquisition

The macOS leg is in the same matrix. Between 2026-11-02 and 2026-11-05 GitHub
cancelled hosted macOS jobs after the scheduler's **15-minute assignment
timeout**, before any step ran (`actions/runner#4833`, community discussion
#211885; annotations "The job was not acquired by Runner of type hosted" and
"Due to capacity constraints, jobs targeting macOS arm64 runners may
experience longer queue times"). It hit arm64 and Intel labels alike, so
changing the label did not move a job to a healthy pool. Run 46462624951 is the
in-repo example: job `142002685353` was queued at 16:30:16 with an empty
`runner_name`, cancelled at 16:45:16, and the run concluded `failure` while
Linux (1 m 41 s) and Windows (3 m 57 s) had passed.

That was a capacity outage, not a property of a shared matrix — splitting the
leg into `host-smoke-macos.yml` moved the red run, it did not prevent it. A
fresh three-leg probe on 2026-11-30 23:09Z (run `46533923261`) acquired all
three runners within a second and passed, so the legs are one matrix again. The
merged matrix's first push run (`46539471592`, `a373789`, 2026-11-30 23:45:50Z)
acquired all three immediately and finished in 3 m 49 s: ubuntu 1 m 16 s, macOS
1 m 47 s (ahead of Windows), windows 3 m 45 s.

The `test-macos-matrix` probe was a temporary branch workflow. Its file is on no
branch now, but the Actions registration outlived the branch and still appears
in the API; it is disabled (`disabled_manually`) and is not a live workflow.

A macOS leg cancelled with an empty `runner_name` and zero steps is
infrastructure: re-run it with `gh run rerun <run-id> --failed`. Do **not**
silence it with `continue-on-error` — the platform is supported, and a genuine
macOS regression must red the gate.

## `generate-c.yml`

Reusable (`workflow_call`) and manual (`workflow_dispatch`). It checks whether
`generated-c.tar.zst` exists on the Release named by `WASM_VERSION`; if it does,
the job is a no-op. Otherwise it:

1. downloads `WebClient.wasm` from the CDN and verifies `WASM_SHA256`;
2. runs `tools/gen_engine.sh`, the same one command a maintainer runs. It
   configures `tools/wasm2c/CMakeLists.txt`, whose FetchContent verifies
   `WABT_SOURCE_SHA256` and applies `tools/patches/*.patch` with `patch(1)`
   relative to the extracted tree. Do not switch this back to `git apply`:
   FetchContent extracts WABT inside the Weblox worktree, so `git apply`
   resolves paths against the wrong root and can report success without
   changing anything. That bug skipped all three patches on 2026-12-02 and
   made 0.749's `memory.atomic.wait32` hit the writer's `UNIMPLEMENTED` case;
3. translates it, then **fails unless the generated `WC.h` hashes to
   `WC_H_SHA256`** and exactly 32 translation units were produced;
4. packages a deterministic archive (`tar --sort=name`, fixed mtime and
   ownership), checks the compressed bundle against `GENERATED_C_SHA256`, and
   uploads `generated-c.tar.zst`. Without normalization the same generated
   code produced a different hash on every run (measured `cfed6d03` then
   `803ec4ba`), so the pin could never match a fresh generation.

`workflow_dispatch` only appears for a workflow Actions has indexed, which means
one that exists on the default branch. Since 2026-11-30 that is `host-c`, so a
standalone dispatch of this file works. Before the flip it did not: the default
was `main`, which has no `.github` directory at all. The other route still
works — delete `generated-c.tar.zst` from the Release and run
`build-engine.yml`, whose `generate_c` job recreates it before the matrix
starts.

The `WC.h` check is the gate: a generator, patch or pin mismatch changes the
header, and the job fails instead of publishing a bundle that cannot link
against the pinned header. The bundle check is a second, narrower gate: the
compressed hash is what CMake verifies for `WEBLOX_ENGINE_MODE=source`, so a
changed zstd build fails here with the new hash named instead of breaking every
consumer later. `force` regenerates an existing asset. `tools/gen_engine.sh`
prints configure, generator-build and translation times separately, so a
runner run records all three. Measured on a Linux x86-64 dev machine: 39 s to
build the generator, 47 s to translate, 32 TUs, ~2.3 GB. The 0.749 run
(`46932993883`) measured **20 s** of translation and **2,409,937,745 B** in 32
units; deterministic packaging took **419 s**. `WC.h` is
`5f58ea91…` and the reproducible bundle is `683533f2…`.

## `build-engine.yml`

Manual (`workflow_dispatch`) builder for the prebuilt engine bundles. Inputs:

- `opt` — optimisation level for the generated C (default `O0`; dispatch
  `O3` for a release asset).
- `force` — overwrite assets that already exist on the Release (default false).
- `debug` — embed generated-C line tracing in a Linux bundle.
- `publish` — upload the bundle (default true). Set `publish=false` to compile
  and time a bundle without touching the pinned asset; this is the measurement
  mode for `opt=O3`.
- `wc0_opt` — optimisation for `WC_0.c` only (default empty, i.e. same as
  `opt`). The name carries the variant
  (`engine-<platform>-static-o3-wc0o0.tar.zst`), so a demoted unit can never
  replace a pinned all-O3 asset. Measured with `opt=O3 wc0_opt=O0
  publish=false` (run `46713292685`): 43 m 59 s on linux-x64 and 29 m 56 s on
  windows-x64.
- `platforms` — comma-separated subset of `linux-x64,macos-arm64,windows-x64`
  (default `all`). A leg outside the list exits in its second step and uploads
  no `timings-<platform>` artifact, so a skipped leg cannot be mistaken for a
  measurement.

Before the toolchain step, each matrix leg resolves the target asset name and
looks it up on the Release. If it is already published and `force` is not set,
all compile, archive and package steps are skipped. Without that check a
re-dispatch at an already-published opt recompiled the whole engine (17 min at
O0, 4 h at O3) only to skip the upload at the end.

There is no `push` trigger. A push run carries no inputs, so it would default
to `opt=O0` and `publish=true` and could publish a development bundle; the
three push runs measured on 2026-11-30 were also all `cancelled` with zero jobs
while queued behind an in-flight dispatch. Use `workflow_dispatch`.

A `generate_c` job calls `generate-c.yml` first (`needs:`), so a missing
`generated-c.tar.zst` is generated and verified before the matrix starts. There
is no separate `prepare` job: each job resolves the Release through the shared
`.github/actions/engine-release` action, so the tag logic exists once and a
missing Release is created idempotently. The three-platform matrix then
downloads the asset, verifies its compressed hash and **re-checks the extracted
`WC.h` against `WC_H_SHA256`**; there is no unpinned `ci-local-wasm2c-generated`
fallback any more. It compiles the generated `WC_*.c` together with the
vendored WABT runtime and pinned SIMDE headers in parallel, then archives them
into `engine-<platform>-static-<opt>.tar.zst`. The opt level is part of the name
so a rebuild cannot silently replace a pinned asset. The bundle is uploaded to
the Release named by `WASM_VERSION` with three retries and an idempotent skip
when the asset already exists (unless `force` is set). A concurrency group
prevents two runs from racing on the Release asset endpoints.

Each compile is timed individually. The step prints the ten slowest translation
units and the totals, and uploads the full list as `timings-<platform>`
(retained with the run even when the build fails). Each line is
`<seconds> <bytes> <file>`, so a slow unit can be compared with its size
instead of guessed at. A bare
`wait` returns success when a parallel child fails, so the loop waits on every
pid explicitly and the job fails on the first bad TU instead of archiving an
incomplete object set. The archive step checks that `rt-wasm-rt-impl.o` is in
the library, because the host links the archive only and the runtime has no
other carrier.

If `force` is used, the new archive bytes change: update the corresponding
`ENGINE_*_SHA256` value in `deps/pins.env` in the same commit, otherwise host
downloads will fail hash verification.

## `build-host.yml`

Packages the host as the two artifacts in `docs/RELEASE.md`. Manual
(`workflow_dispatch`) and reusable (`workflow_call`); the three-leg matrix uses
the shared `verify-toolchain` action and the same `data/meta.json` freshness
check as `host-smoke`, configures with `CMAKE_INSTALL_PREFIX` pointed at a
staging directory (the `.pc` bakes it), builds, runs `ctest`, installs and tars
the result.

Artifact-only: no step uploads to a Release, so a dispatch cannot publish a
host version. Tagging `weblox-vX.Y.Z` stays manual.

Every leg then checks the installed package rather than the source tree: it
copies `WC.h` into the staging prefix (the engine is a separate package),
compiles a consumer that includes `<weblox/prepare.h>` from the installed
headers alone, and requires `weblox.pc` to name both archives with the engine
first.

**`pkg-config` on `windows-latest` is Strawberry Perl's shim, not a working
`pkg-config`.** It aborts before printing anything — `Can't locate Pod/Usage.pm
in @INC` — so the Windows leg cannot ask it for `--cflags` or `--libs` (run
`46724328101`). It reads `weblox.pc` as text and compiles the consumer with the
`-I` paths the file would have printed. Do not add a `pkg-config` dependency to
a Windows leg and expect it to work.

The archive check matches the stems `webloxengine` then `webloxhost`, not
`libwebloxengine`: Windows drops the Unix `lib` prefix (`webloxengine.lib`).
The packaging glob is `*webloxhost.*` for the same reason — `libwebloxhost.*`
failed the Windows leg twice (runs `46736841983`, `46740874826`).

The full consumer **link** is a local Linux check, not a CI one. The runners
build SDL3 and curl from source, so a link through the `.pc` would resolve
`-lSDL3`/`-lcurl` against those static archives and fail on their own transitive
dependencies — testing the SDK layout rather than this package. The link is
verified on Linux against system SDL3/curl/OpenSSL (`docs/HOST-PARITY.md`).

Measured on run `46741730868` (`027341d`): linux-x64 3 m 26 s, windows-x64
6 m 07 s and macos-arm64 7 m 23 s (after a 5-minute queue). The host tarballs
were 236,507 B / 249,707 B / 225,832 B and the pre-linked binary tarballs
98,911,458 B / 100,509,135 B / 131,847,934 B.

## Hash pinning

`deps/pins.env` is the single source of truth for every download. CMake reads
`WASM_VERSION`, `ENGINE_LINUX_STATIC_SHA256`, `ENGINE_MACOS_STATIC_SHA256`,
`ENGINE_WINDOWS_STATIC_SHA256`, `WC_H_SHA256`, `GENERATED_C_SHA256`,
`SIMDE_SHA256`, `WABT_VERSION` and `WABT_SOURCE_SHA256`, `CURL_SHA256`, `SDL3_SHA256`,
`YYJSON_SHA256` and `MINICORO_SHA256`, plus the new
`DAWN_VERSION`/`DAWN_SHA256`,
`NGTCP2_VERSION`/`NGTCP2_SHA256`, `NGHTTP3_VERSION`/`NGHTTP3_SHA256` and
`SFPARSE_VERSION`/`SFPARSE_SHA256` (nghttp3's git submodule).
`cmake/FetchAsset.cmake` passes each hash to
`file(DOWNLOAD ... EXPECTED_HASH SHA256=...)`, so a tampered or stale asset is
rejected before it is unpacked. `build-engine.yml` applies the same rule to
the generated-C bundle and SIMDE tarball with an explicit SHA-256 check before
use. Nothing is trusted based on the URL alone.

## Optional native backends

`cmake/Dependencies.cmake` fetches the pinned ngtcp2 and nghttp3 tarballs with
the curl + `file(SHA256)` + `FetchContent SOURCE_DIR` pattern used for curl and
SDL3. It configures each once into `${build}/assets/<name>-build` with
`ENABLE_LIB_ONLY=ON`, `ENABLE_STATIC_LIB=ON`, `ENABLE_SHARED_LIB=OFF` and
`BUILD_TESTING=OFF`, then links the resulting archives once into `weblox`.
`WEBLOX_HAVE_NGTCP2`, `WEBLOX_HAVE_NGHTTP3` and `WEBLOX_HAVE_NGTCP2_TLS` are
defined only when the corresponding archive is actually linked; a failed
download, failed nested build or missing TLS provider leaves the original
no-op logging path and the smoke test intact. No distro packages are needed:
OpenSSL, when present, supplies QUIC TLS via `libngtcp2_crypto_ossl`.

### Dawn

Dawn is pinned at commit `2dc7e645fb7e7d8d10f37bd0e02f622c662e8177`
(`DAWN_VERSION`); its hash-verified tarball can be fetched with
`-DWEBLOX_DAWN_SOURCE=ON` for the `include/` tree. The tarball has no
third_party checkouts, so it cannot produce a linkable library. That build now
lives in `.github/workflows/build-dawn.yml` (`workflow_dispatch` and changes to
itself or `deps/pins.env`): it installs depot_tools, checks out Dawn at
`DAWN_VERSION`, copies `scripts/standalone.gclient`, runs `gclient sync`, and
builds `webgpu_dawn_shared` with Vulkan only via GN/Ninja. The job uploads a
`dawn-linux-x64-vulkan-<rev>.tar.zst` containing
`include/webgpu/webgpu.h` and `lib/libwebgpu_dawn.so`, plus a SHA-256 and a
`BUILD.txt` recording the revision and GN args.

First run `46971098727` (2026-12-02) compiled **1,391 of 1,403** targets and
failed at the shared-library link with duplicate symbols
(`dawn::AlignedAlloc`, `dawn::AlignedFree`, `dawn::ValidateCallbackMode`, …).
The cause was `dawn_complete_static_libs=true`: it makes the `:static` target a
complete archive, and `webgpu_dawn_shared` then links that archive plus the same
dependency objects again. The argument is removed for the shared build.

Second run `46986631882` (same day) built and linked
`libwebgpu_dawn.so` successfully in **8m 08s** (all **1,403** targets) and then
failed in the staging step: it looked for
`out/Release/gen/include/webgpu/webgpu.h`, but the public `webgpu.h` is the
forwarding header `include/webgpu/webgpu.h` (`#include "dawn/webgpu.h"`), and
the generated file is `out/Release/gen/include/dawn/webgpu.h`. The stage step
now copies those two paths. That run's whole job took **25m 10s**; the checkout
and `gclient sync` dominate. These are timings for the failed runs, not a green
build, and the install tree has still not been measured.

A real WebGPU backend is enabled only when a linkable `webgpu_dawn` library is
found (`-DWEBLOX_DAWN_LIBRARY=/path/to/libwebgpu_dawn.so`) together with its
`webgpu/webgpu.h`; that defines `WEBLOX_HAVE_DAWN`. Native-window surfaces are
compiled when a CMake compile probe finds the platform descriptor in the
installed header (on by default, `-DWEBLOX_DAWN_SURFACE=OFF` to disable).

`webgpu.c` implements a real Dawn instance, adapter and device with the WebGPU
C API and forwards known names from `webgpu_dispatch()` to real Dawn functions.
`webtransport.c` implements QUIC connect, TLS/ALPN `h3`, certificate pin
verification from `joinScript`, an HTTP/3 CONNECT stream, stream DATA in both
directions, DATAGRAM send/receive and close, all guarded by SDL3 (timers) and
guarded platform socket headers.

The CONNECT response is validated: `:status` is captured by `recv_header` and
must be 2xx, otherwise `rbx_wasm_rna_on_connect_error` fires with code `-4` and
the status is logged. DATAGRAM completion comes from ngtcp2's
`ack_datagram`/`lost_datagram` callbacks, keyed by the guest's `(hi, lo)` id, so
`on_datagram_acked` no longer fires merely because the packet was written.
Remaining `WT_TODO` item: unsolicited engine stream IDs are tracked but not
mapped to new QUIC bidi streams. It does not affect transport setup or the smoke
test. The whole QUIC/h3 path only compiles when the pinned ngtcp2/nghttp3
archives are fetched, so a default build does not cover it — verify changes
against `build-static`, which has them.

GLES dispatch resolves every imported `gl*` symbol through
`SDL_GL_GetProcAddress` (or GLAD when built), queries real context attributes,
and returns invalid GL values rather than fabricated capabilities when an entry
point is missing.
