# Engine update runbook

Roblox ships a new WebClient regularly. **Every client build is a new engine**:
the export numbers change, the `f<number>` functions move, the opcode encoding
can change, the import set can change, and `InExperience.rbxm` changes. Nothing
auto-updates. This is the procedure; follow it in order.

If a step cannot be completed, stop and write down what is unknown. Never
"make it link" by guessing a number or a symbol.

## 0. Before touching anything

```sh
git switch host-c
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

## 3. Audit the import surface before generating anything

```sh
python3 tools/wasm_imports.py /tmp/WebClient.wasm
python3 tools/wasm_imports.py /tmp/WebClient.wasm --diff .cache/gen/WC/WC.h
```

The first command is the truth about what the new client requires. The second
shows what the previous generated header can call. Expected categories: `gl`,
`webgpu`, `webtransport`, `opfs`, `embind`, `emscripten`, `other`.

**If an import is new, the host does not implement it yet.** The generated stub
will trap and print its own name; that is deliberate. Decide explicitly whether
to implement it or to accept that feature being unavailable. Never replace a
trap with a silent no-op.

### Read `WebClient.js`

Open the `env` object (`We={...}`) and compare its keys with the wasm import
list. For the current pin both are 343 keys (335 env functions + `memory` + 7
WASI) and match exactly. If the JS has a key the wasm does not import, it is
usually a WASI function or a dead library helper; if the wasm imports a key the
JS does not provide, the build is inconsistent — stop and investigate.

`WebClient.js` is the authoritative answer to "what should this import return?".

### Compare hook arity mechanically

A hook can keep its name and change its signature. `1ef` added a 14th argument
to `rbx_wasm_rna_connect_js` (13 in `f807`), which surfaces only as
`conflicting types for 'w2c_env_rbx_wasm_rna_connect_js'` when the host
compiles — on all three legs at once. Do not eyeball it: parse the declarations
out of the shipped `WC.h` and compare parameter counts with the definitions in
`src/*.c`. For `1ef` that is **336** declarations against **209** host
definitions and exactly **one** mismatch.

## 4. Regenerate the C (the step CI does not do)

The old published bundle (`f807`) was produced by an unrecorded invocation; its
`WC.h` is 63 imports short. The new `1ef` bundle is generated with **WABT
1.0.42** plus `tools/patches/0001..0003`. Stock 1.0.42 cannot do it: it aborts
on `memory.atomic.wait32/wait64/notify` and its SIMD helpers reject shared
memories. The three patches are applied to the same 1.0.42 version vendored in
`deps/wabt/`; there is no mixed generator/runtime pair.

Apply the patches to a clean checkout:

```sh
git clone --depth 1 --branch 1.0.42 https://github.com/WebAssembly/wabt.git
cd wabt
git apply /path/to/Weblox/tools/patches/0001-wasm2c-atomic-wait-notify.patch
git apply /path/to/Weblox/tools/patches/0002-wasm2c-shared-simd.patch
git apply /path/to/Weblox/tools/patches/0003-wasm2c-shared-default32.patch
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=OFF
ninja -C build wasm2c
```

Generate (no `--enable-exceptions`: 1.0.42 enables exception handling by
default; the flag that exists is `--disable-exceptions`):

```sh
build/wasm2c --enable-threads --no-debug-names \
  --module-name=WebClient --num-outputs=32 \
  /tmp/WebClient.wasm -o WC.c
```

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
ENGINE_LINUX_STATIC_SHA256
ENGINE_MACOS_STATIC_SHA256
ENGINE_WINDOWS_STATIC_SHA256
```

Never update `WASM_VERSION` without the engine hashes, and never update an
engine hash without the asset it names. A partial bump fails hash verification
at configure time — which is the good outcome; the bad outcome is linking an
engine from a different client build.

## 6. Build the engine

Dispatch `build-engine.yml` with `opt=O3` and the new `WASM_VERSION`. The
workflow creates the Release tag if needed. Wait for all three legs; download
each asset, verify its SHA-256, and fill in the static pins.

If you are iterating, `opt=O0` is for development only. Never ship it: the
measured linux-x64 executable is 962 MB at O0.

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

Then push `host-c` and let `host-smoke` run on Linux, macOS and Windows. **All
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
| `conflicting types for 'w2c_env_*'` | an existing hook changed arity between client versions |

## Checklist

- [ ] version resolved from `WebClientApp`, status and body recorded
- [ ] wasm + JS downloaded, size and SHA-256 recorded
- [ ] import audit run; new imports classified and decided
- [ ] `WebClient.js` `env` object compared with the wasm
- [ ] hook arity compared with every `WC.h` declaration, mechanically
- [ ] generated C regenerated with a recorded wasm2c version
- [ ] `WC.h` diffed; missing imports explained
- [ ] one TU compiled before publishing (old header uses the overlay; new header uses `src/atomics.c`)
- [ ] all pins updated in one commit
- [ ] engine built at O3 on all three platforms
- [ ] named exports re-checked; zero `f<number>` hooks
- [ ] InExperience and Luau checks re-run
- [ ] `SMOKE_OK` locally, then `host-smoke` green on Linux/Windows and
      `host-smoke-macos` green. A macOS `createThunk: FIXME: thunk range
      overrun` means the archive grew: read the largest `__text` input
      section and raise `--slop_scale` above section_size / 12 in
      `CMakeLists.txt`
