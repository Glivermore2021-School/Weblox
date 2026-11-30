# CI

Three GitHub Actions workflows cover the clean C host. All use only stock
CMake (3.20+), Python 3, `zstd` and a C11 compiler.

## `host-smoke.yml`

Portability gate for the platforms that can always get a runner. Runs on
`workflow_dispatch`, `workflow_call`, and pushes to `host-c` that touch CMake
sources, `cmake/`, `deps/`, `src/`, `tools/`, `.github/actions/` or the workflow
itself. Permissions are read-only and runs for the same ref are serialized
without cancelling a running matrix: new pushes queue instead of killing the
current run.

A Linux/Windows matrix (`fail-fast: false`, `bash` shell) verifies the
toolchain, then runs configure, build and `ctest` as separate steps. The check
lives in `.github/actions/verify-toolchain` and is shared with the macOS
workflow, so a new tool requirement is added once; it installs `zstd` only when
absent and requires CMake >= 3.20. No distro packages are installed for
libraries: `cmake/Dependencies.cmake` builds pinned curl and SDL3 source
tarballs when system packages are unavailable. Each step tees its output into
`ci-logs/`; the logs are uploaded as an artifact on failure. Both platforms
consume the same prebuilt static archive; no leg compiles the engine.
Source mode (`-DWEBLOX_ENGINE_MODE=source`) remains the validation path for
generated-C changes and compiles at `WEBLOX_ENGINE_OPT=O0` (default); shipped
bundles are built at O3 by `build-engine.yml`. A passing test prints
`SMOKE_OK`. No leg sets `continue-on-error`: a green run means Linux and
Windows passed.

## `host-smoke-macos.yml`

The macOS leg: same triggers and the same configure/build/test shape, one
`macos-latest` job. It passes `install-lld: 'true'` to the shared toolchain
check because the static link needs `ld64.lld` (`brew install lld`); see
[`docs/ENGINE.md`](ENGINE.md#linking-on-macos) for why. The toolchain check
prints `ld64.lld --version`, because the thunk reserve is sized against LLD's
own semantics. The leg links and passes the smoke test with the current
reserve (run 46476201055, job 3 m 42 s).

It is a **separate workflow** because of a measured infrastructure limit, not
a code difference. GitHub cancels a hosted macOS job whose assigned arm64
machine never comes online after **15 minutes**, before any step runs. Run
46462624951 is the example: job `142002685353` was queued at 16:30:16,
reported an empty `runner_name` with zero steps, and was cancelled at 16:45:16;
the run concluded `failure` while Linux (1 m 41 s) and Windows (3 m 57 s) had
passed. In the shared matrix that cancellation reds the portability gate for
something no commit caused. Upstream confirms the cause: a macOS arm64 machine
is assigned but never comes online, the job is re-queued and cancelled after
~15 minutes, and a re-run usually gets a working machine
(`actions/runner-images#15291`).

So a red `host-smoke-macos` with an empty `runner_name` and no steps is
infrastructure; re-run it with `gh run rerun <run-id> --failed`. Do **not** move
this leg back into `host-smoke.yml`, and do **not** silence it with
`continue-on-error` — the platform is supported, its queue just is not a code
signal.

## `build-engine.yml`

Manual (`workflow_dispatch`) builder for the prebuilt engine bundles. Inputs:

- `opt` — optimisation level for the generated C (default `O0`; dispatch
  `O3` for a release asset).
- `force` — overwrite assets that already exist on the Release (default false).

The same three-platform matrix fetches the pinned `generated-c.tar.zst`
(falling back to the `ci-local-wasm2c-generated` Release), compiles the
generated `WC_*.c` together with the vendored WABT runtime and pinned SIMDE
headers in parallel, then archives them into `engine-<platform>-static-<opt>.tar.zst`.
The opt level is part of the name so a rebuild cannot silently replace a pinned
asset. The bundle is uploaded to the Release named by `WASM_VERSION` with three
retries and an idempotent skip when the asset already exists (unless `force` is
set). A concurrency group prevents two runs from racing on the Release asset
endpoints.

If `force` is used, the new archive bytes change: update the corresponding
`ENGINE_*_SHA256` value in `deps/pins.env` in the same commit, otherwise host
downloads will fail hash verification.

## Hash pinning

`deps/pins.env` is the single source of truth for every download. CMake reads
`WASM_VERSION`, `ENGINE_LINUX_STATIC_SHA256`, `ENGINE_MACOS_STATIC_SHA256`,
`ENGINE_WINDOWS_STATIC_SHA256`, `WC_H_SHA256`, `GENERATED_C_SHA256`,
`SIMDE_SHA256` and `WABT_SOURCE_SHA256`, `CURL_SHA256`, `SDL3_SHA256`,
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

Dawn is pinned at commit `2dc7e645fb7e7d8d10f37bd0e02f622c662e8177`
(`DAWN_VERSION`); its hash-verified tarball can be fetched with
`-DWEBLOX_DAWN_SOURCE=ON` for the `include/` tree. Dawn's GN build needs
depot_tools plus third_party checkouts that GitHub's tarball does not contain,
so a self-contained Dawn library build is **not** attempted here. A real
WebGPU backend is enabled only when a linkable `webgpu_dawn` library is found
(`-DWEBLOX_DAWN_LIBRARY=/path/to/libwebgpu_dawn.so`) together with its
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
