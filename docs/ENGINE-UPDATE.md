# Engine update runbook

Roblox ships a new WebClient regularly. **Every client build is a new engine**:
the export numbers change, the `f<number>` functions move, the opcode encoding
can change, the import set can change, and `InExperience.rbxm` changes. Nothing
auto-updates. This is the procedure; follow it in order.

If a step cannot be completed, stop and write down what is unknown. Never
"make it link" by guessing a number or a symbol.

> **Build scope.** The examples and counts below were measured on `1ef`; they
> illustrate the procedure, not expectations for the next client. Re-run every
> step for the build being adopted.

## 0. Before touching anything

```sh
git switch main
git pull
git status --short          # must be empty
cmake --build build-static -j
ctest --test-dir build-static --output-on-failure
```

Record the current pins so a rollback is one revert:

```sh
git rev-parse HEAD
grep -E '^(WASM_VERSION|WASM_SHA256|WC_H_SHA256|GENERATED_C_SHA256|ENGINE_.*_STATIC_SHA256)=' deps/pins.env
```

## 1. Resolve the new client version

```sh
curl -sS https://clientsettings.roblox.com/v2/client-version/WebClientApp
```

Record the HTTP status and the exact body. Use `clientVersionUpload` — for
example `version-1ef59424f70d4932-RobloxWebClient` is the full tag; the hash is
`version-1ef59424f70d4932`.

Do **not** use `WindowsPlayer` and do **not** scrape `play.roblox.com`. Both are
verified traps; see `ENGINE.md`.

## 2. Download and hash the inputs

```sh
V=version-<clientVersionUpload>-RobloxWebClient
BASE=https://setup.rbxcdn.com/webclient/$V
curl -sS -o /tmp/WebClient.wasm "$BASE/WebClient.wasm" -w '%{http_code} %{size_download}\n'
curl -sS -o /tmp/WebClient.js   "$BASE/WebClient.js"   -w '%{http_code} %{size_download}\n'
sha256sum /tmp/WebClient.wasm /tmp/WebClient.js
```

Also fetch `WasmPlayer.js`, `audio-processor-fast.js` and
`InExperience.rbxm`, record their status/size/SHA-256 in `ENGINE-SOURCE.md` and
`INEXPERIENCE.md`. A 403 means the wrong upload hash.

Then fetch the asset index and regenerate the list the VFS registers:

```sh
V=version-<clientVersionUpload>-RobloxWebClient
curl -sS -o data/WebClient.fsindex.txt \
  "https://setup.rbxcdn.com/webclient/$V/WebClient.fsindex.txt" \
  -w '%{http_code} %{size_download}\n'
python3 tools/fsindex_to_meta.py data/WebClient.fsindex.txt data/meta.json
```

`WebClient.fsindex.txt` is the file `WasmPlayer.js` hands to
`rbx_fs_load_index`; `data/meta.json` is derived from it. Commit both. A stale
size here surfaces at boot as `No verified patch could be loaded` with a
`want=` that does not match the CDN.

## 3. Audit the import surface before generating anything

```sh
python3 tools/wasm_imports.py /tmp/WebClient.wasm
python3 tools/wasm_imports.py /tmp/WebClient.wasm --diff .cache/gen/WC/WC.h
```

The first command is the truth about what the new client requires. The second
shows what the previous generated header can call. Expected categories: `gl`,
`webgpu`, `webtransport`, `opfs`, `embind`, `emscripten`, `other`.

To compare two builds directly, including named exports (not just imports):

```sh
python3 tools/engine_diff.py OLD/WC.h .cache/gen/WC.h
python3 tools/engine_diff.py OLD/WebClient.wasm /tmp/WebClient.wasm
```

`OLD` can be `.cache/engine-static/x-<platform>/` from the previous pin. The
tool reports byte identity, the import sets, and named-export additions and
removals; `f<number>` exports are counted only, because every client renumbers
them. `--fail-on-change` makes it exit 1, which is what a review gate wants.

**If an import is new, the host does not implement it yet.** The generated stub
will trap and print its own name; that is deliberate. Decide explicitly whether
to implement it or to accept that feature being unavailable. Never replace a
trap with a silent no-op.

### Read the loader (`WasmPlayer.js` → `WebClient.js`)

`WasmPlayer.js` is the bootstrap that currently names `WebClient.js` and
`WebClient.wasm`; the filename is not a stable interface. Read the bootstrap
first if the URL 404s, then open the loader it names.

Open the `env` object (`We={...}`) and compare its keys with the wasm import
list. For the current pin both are 343 keys (335 env functions + `memory` + 7
WASI) and match exactly. If the JS has a key the wasm does not import, it is
usually a WASI function or a dead library helper; if the wasm imports a key the
JS does not provide, the build is inconsistent — stop and investigate.

`WebClient.js` is the authoritative answer to "what should this import return?".

That file also contains the `Gr` asm-const closure table behind
`emscripten_asm_const_*`. Its numeric keys are **build-specific**: `1ef` has 55
(9,098,847–9,120,436) and the live `aef21dbbee1e453e` has **59**
(9,165,958–9,187,167); the 1ef keys do not fire on aef, so a table keyed for
the wrong build silently returns 0 (measured 2026-12-03). Extract `Gr` and
compare it with `src/asm_const.c` before assuming a hook still fires; the
extractor is in `ENGINE-SOURCE.md` §3.

### Compare hook arity mechanically

A hook can keep its name and change its signature. `1ef` added a 14th argument
to `rbx_wasm_rna_connect_js` (13 in `f807`), which surfaces only as
`conflicting types for 'w2c_env_rbx_wasm_rna_connect_js'` when the host
compiles — on all three legs at once. Do not eyeball it: parse the declarations
out of the shipped `WC.h` and compare parameter counts with the definitions in
`src/*.c`. For `1ef` that is **336** declarations against **209** host
definitions and exactly **one** mismatch.

## 4. Regenerate the C

The generator is pinned, not reconstructed by hand. `tools/wasm2c/CMakeLists.txt`
uses FetchContent with `WABT_VERSION` + `WABT_SOURCE_SHA256` from
`deps/pins.env`, applies `tools/patches/*.patch` through `PATCH_COMMAND`, and
builds only `wasm2c`. Stock 1.0.42 cannot generate this module: it aborts on
`memory.atomic.wait32/wait64/notify` and its SIMD helpers reject shared
memories.

```sh
tools/gen_engine.sh /tmp/WebClient.wasm
# build-wasm2c/generated/WC*.c, WC.h, WC-impl.h; prints the WC.h SHA-256
```

Or run `build-engine.yml` with `generated-c.tar.zst` absent; its `generate_c`
job does the same in CI and refuses to publish a bundle whose `WC.h` differs
from `WC_H_SHA256` or whose compressed bytes differ from `GENERATED_C_SHA256`.
(A standalone `generate-c.yml` dispatch is available because the file is on the
repository default branch, `main`; it was not dispatchable while the old IWA
`main` was the default.) The invocation is
part of the CMake project (`--enable-threads --no-debug-names
--module-name=WebClient --num-outputs=32`); no `--enable-exceptions`, because
1.0.42 enables exception handling by default.

Do not assume a newer WABT works. `main` at `2cefeba` (2026-11-30) aborts in
`CWriter::Write` at `src/c-writer.cc:4429`, the shared `UNIMPLEMENTED` case for
`AtomicWait` / `AtomicNotify` / `CallRef` / `ReturnCallRef`. Upstream PRs #2925
(wait/notify) and #2926 (shared-memory SIMD) port the fixes but are draft; the
pinned 1.0.42 plus the three patches is the supported generator.

Measured on a Linux x86-64 dev machine: generator build **39 s**, translation
**47 s**, and the output `WC.h` is byte-identical to the pin. The 93 s figure
below is from the slower machine that produced the published bundle.

Then:

1. `WC.h`, `WC-impl.h` and `WC_*.c` are the bundle (32 C files, ~2.3 GB).
   Measured on `1ef`: 93 s; `WC.h` 288,369 B; `WC-impl.h` 8,596,155 B.
2. Run `python3 tools/wasm_imports.py /tmp/WebClient.wasm --diff WC.h`.
   The measured result is 342 imports, 336 declared, **0 missing** — including
   the WebGPU surface and the two web-client hooks. If a later build is short,
   stop and record which names are absent; do not publish.
3. Compile one translation unit with the host include paths before packaging.
   `WC_16.c` (52 MB) passes `clang -std=gnu11 -fsyntax-only` in 18 s, 0 errors
   on `1ef`. The new header declares `wasm_rt_atomic_*`; `src/atomics.c`
   implements them. Only the old `f807` header needs the overlay redirect.
4. Publish `generated-c.tar.zst` and record its SHA-256. This is an immutable
   asset; give it a versioned name if the old one must stay.

Pin the generator version, the three patch hashes from
`tools/patches/README.md`, and the exact command in `meta.json` (or in this
document until the release workflow produces `meta.json`).

## 5. Update every pin in one commit

`deps/pins.env` is one unit. Change together:

```
WASM_VERSION
WASM_SHA256
WC_H_SHA256
GENERATED_C_SHA256
ENGINE_LINUX_STATIC_O0_SHA256 / ENGINE_LINUX_STATIC_O3_SHA256
ENGINE_MACOS_STATIC_O0_SHA256 / ENGINE_MACOS_STATIC_O3_SHA256
ENGINE_WINDOWS_STATIC_O0_SHA256 / ENGINE_WINDOWS_STATIC_O3_SHA256
```

The opt levels have separate hashes and separate asset names.  A missing level
leaves its hash empty and CMake falls to the next published lower level
(O3 -> O2 -> O1 -> O0); it never pairs an archive with another level's hash.  Set the hash only after the asset
is published; `WASM_VERSION` and `WC_H_SHA256` must both name the same client
build that the archive was built from.

Never update `WASM_VERSION` without the engine hashes, and never update an
engine hash without the asset it names. A partial bump fails hash verification
at configure time — which is the good outcome; the bad outcome is linking an
engine from a different client build.

## 6. Build the engine

Both opt levels are pinned per client generation, and the opt level is part of
the asset name, so one can never replace the other. They have different jobs:

- **O3 ships.** Every bundle a user downloads links an all-O3 archive. This is
  the expensive leg (1 h 38 m on linux-x64 at all-O3, measured run
  `47145531396`).
- **O0 is the gate and the debug loop.** It builds in minutes, and
  `WEBLOX_ENGINE_OPT=O0` selects it for local runs. It is not what a bundle
  ships: the measured linux-x64 executable is 962 MB at O0. Keeping it is not
  optional — `source` mode defaults to O0 and is the validation gate for every
  generated-C change.

Dispatch `build-engine.yml` with `opt=O3` and the new `WASM_VERSION`. The
workflow creates the Release tag if needed. Wait for all three legs; download
each asset, verify its SHA-256, and fill in the static pins.

Every leg uploads `timings-<platform>` with `<seconds> <bytes> <file>` per
translation unit plus the runtime objects. Read it before accepting a slow
build: it names the TU that sets the wall clock and lets size be compared with
codegen time. The job log prints the same slowest-ten list. To collect that
measurement without replacing a pinned asset, dispatch with `publish=false`;
the compile still runs and uploads its timings, but the Release is untouched.

For the development loop, dispatch `opt=O0` first and iterate against that
archive; take O3 once the run is understood. `opt=O3, wc0_opt=O0` is a
2.2x-2.9x faster O3 leg on the runners (run `46713292685`), but it publishes a
differently named asset, so it cannot replace the pinned all-O3 one.

A change under `deps/wabt/` is compiled into every archive. In `source` mode it
takes effect on the next host build; a prebuilt host keeps using whatever
runtime its archive was built with. Republish the archives and bump the pins in
the same change, or the two modes disagree.

## 7. Re-verify the host's engine references

The host binds imports **by name**; there are no import indices. It calls 19
named exports, and zero `f<number>` hooks (verify with
`grep -rhoE 'w2c_WebClient_[A-Za-z0-9_]+' src/ | sort -u`). Re-check that list
against the new `WC.h`:

```sh
grep -rhoE 'w2c_WebClient_[A-Za-z0-9_]+' src/ | sort -u > /tmp/host-names.txt
while read -r n; do grep -q "\b$n\b" .cache/gen/WC/WC.h || echo "MISSING $n"; done < /tmp/host-names.txt
```

A missing name is a hard failure. A name that exists but changed meaning is the
silent failure the docs warn about; that is why the list is short and reviewed.

## 8. Re-check the client artefacts

- **Luau**: the public host does not execute Luau. The executor must re-check
  `encode = op * 227` / `enc * 203` against the new build.
- **InExperience.rbxm**: re-run the checklist in `INEXPERIENCE.md` — wrapper
  bytes, v14/types3 header, signature trailer, instance counts.
- **WebTransport**: the `rbx_wasm_rna_*` surface must still match. The host
  validates the HTTP/3 CONNECT `:status`; re-check the JS hook names and the
  stream/datagram semantics.

## 9. Run the gate

```sh
cmake -S . -B build-static -DCMAKE_BUILD_TYPE=Release
cmake --build build-static -j
ctest --test-dir build-static --output-on-failure     # must print SMOKE_OK
ldd build-static/weblox | grep -i webloxengine && echo "unexpected engine dep"
```

Then push `main` and let `host-smoke` run on Linux, macOS and Windows. **All
three must pass.** The workflow no longer marks non-Linux legs
`continue-on-error`; a green run that hides a Windows failure is not a gate.

## 10. Rollback

The previous pins are one revert away. Because Release assets are immutable,
the old engine bundle still exists. Revert the pin commit, rebuild, and run the
smoke test. Do not delete the new Release; mark it bad in the release notes.

## Failure modes that do not announce themselves

| Symptom | Likely cause |
| --- | --- |
| `SMOKE_OK` but a trap at the first indirect call | archive linked lazily instead of whole-archive |
| Link succeeds, wrong behaviour later | a stale `f<number>` or a named export moved |
| Hash mismatch at configure | partial pin bump |
| Windows-only abort at startup | engine constant resolved through a DLL that is not there |
| WebGPU/GL mismatch | generated C omits imports the wasm requires |
| New import silently does nothing | someone replaced the trapping stub with a no-op |
| `No verified patch could be loaded`, `want=` differs from the CDN | stale asset index; regenerate `data/meta.json` from `WebClient.fsindex.txt` |
| `conflicting types for 'w2c_env_*'` | an existing hook changed arity between client versions |

## Checklist

- [ ] version resolved from `WebClientApp`, status and body recorded
- [ ] wasm + JS downloaded, size and SHA-256 recorded
- [ ] `WebClient.fsindex.txt` fetched; `data/meta.json` regenerated and committed
- [ ] import audit run; new imports classified and decided
- [ ] loader (`WasmPlayer.js` → the `WebClient.js` it names) `env` object compared with the wasm
- [ ] hook arity compared with every `WC.h` declaration, mechanically
- [ ] generated C regenerated by `tools/gen_engine.sh`; `WC.h` matches `WC_H_SHA256`
- [ ] `tools/engine_diff.py` run on both builds; added imports and removed named exports explained
- [ ] one TU compiled before publishing (old header uses the overlay; new header uses `src/atomics.c`)
- [ ] all pins updated in one commit
- [ ] engine built at O0 (gate) and O3 (ship) on all three platforms
- [ ] named exports re-checked; zero `f<number>` hooks
- [ ] InExperience and Luau checks re-run
- [ ] `SMOKE_OK` locally, then `host-smoke` green on Linux, Windows and macOS.
      A macOS `createThunk: FIXME: thunk range
      overrun` means the archive grew: read the largest `__text` input
      section and raise `--slop_scale` above section_size / 12 in
      `CMakeLists.txt`
