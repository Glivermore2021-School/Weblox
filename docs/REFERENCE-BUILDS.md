# Prior art: the Weblox `build-engine` workflow

This is the history of the builder, kept because two of its decisions are
non-obvious and easy to undo by accident. The live workflow is
`.github/workflows/build-engine.yml`; [`CI.md`](CI.md) describes it as it is
today.

> **Build scope.** The run numbers and timings here are historical. `1ef` is
> the current pin and `f807` is retired; a client update is a new engine build,
> so re-measure rather than quoting these as current.

## Corrections to the earlier version of this document

The Pluto copy said the host branch was gone and that the workflow built a
shared library. Both are out of date:

- The host branch is restored; on 2026-12-05 `host-c` was renamed `main`.
- The workflow is **static only**. It publishes
  `engine-<platform>-static-<opt>.tar.zst`; no `.so`, `.dylib`, `.dll`, `.def`
  or import library is produced.
- The old Windows limitation (DLL missing `wasm_rt_*`) no longer applies,
  because a static archive carries the runtime.

## What the builder does

Manual `workflow_dispatch` with inputs `opt` (default `O0`), `force` and
`debug`, plus a push trigger on the workflow file itself.

**`prepare`** (`ubuntu-latest`) reads `deps/pins.env`, derives the Release tag
from `WASM_VERSION`, and creates the Release if it is missing. The tag is the
client version, so assets and the wasm they came from cannot drift apart.

**`build`** runs a three-OS matrix (`fail-fast: false`, `timeout-minutes: 360`,
`bash` on every runner):

| Runner | Platform |
| --- | --- |
| `ubuntu-latest` | `linux-x64` |
| `macos-latest` | `macos-arm64` |
| `windows-latest` | `windows-x64` |

It compiles the 32 generated translation units in parallel (capped at 3 on
macOS, whose runners have 7 GB), then archives them with `ar`/`llvm-ar`.

## The non-obvious parts

### 1. It does not run `wasm2c`

CI downloads `generated-c.tar.zst`, verifies `GENERATED_C_SHA256`, and compiles
that. Generation happens once, offline, and is published as its own asset.
Three platforms re-running `wasm2c` on a 102 MB module would be pure waste.

Consequence: **the generator invocation is not in CI**. It is a manual step in
[`ENGINE-UPDATE.md`](ENGINE-UPDATE.md). Record the exact generator version and
command when you do it.

### 2. Patches go through a clang VFS overlay

The old `f807` `WC-impl.h` ships no-op atomic stubs. The released header is
never edited; `tools/make_overlay.py` writes a corrected copy into the build
directory and a clang VFS overlay (`-ivfsoverlay`) substitutes it at compile
time. The new `1ef` header declares `wasm_rt_atomic_*` and `src/atomics.c`
implements them, so it needs no atomic redirect. `--trap-trace` additionally
redirects `TRAP()` to log the generated C source line.

Keep this pattern: one overlay generator, no edited generated source, identical
code on every platform.

### 3. Windows is clang, not MSVC

The vendored WABT 1.0.42 headers use C11 `_Atomic`, which MSVC cannot parse.
`CC=clang` is forced everywhere. The static link uses
`-Wl,/WHOLEARCHIVE:` because a bare `/WHOLEARCHIVE:` is parsed as an input
file by the clang driver.

### 4. The opt level is part of the asset name

Without it, a rebuild at a different opt level silently replaces an asset whose
SHA-256 is pinned in `deps/pins.env`, and every consumer fails hash verification.
That happened once; the naming rule is the fix.

### 5. Concurrency is serialized

Two runs uploading to one Release race on the asset endpoints, so
`concurrency: group: build-engine, cancel-in-progress: false` queues them
instead of cancelling.

## Pinning

`deps/pins.env` is the single source of truth, consumed by CI and by
`cmake/FetchAsset.cmake` via `file(DOWNLOAD ... EXPECTED_HASH SHA256=...)`.

The rule is: **one version bump, one commit**. `WASM_VERSION`, `WASM_SHA256`,
`WC_H_SHA256`, `GENERATED_C_SHA256` and every `ENGINE_*_STATIC_SHA256` change
together. A partial bump produces a host that downloads mismatched pieces and
fails verification, or worse, links an engine from a different client build.
