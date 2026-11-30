# Where the engine comes from, and what is inside it

Current pins, release assets and build mechanics live in
[`ENGINE.md`](ENGINE.md). This file covers the inputs and the internals; it does
not repeat the hash table, so there is only one place to update a version.

## 1. The wasm

URL pattern:

```
https://setup.rbxcdn.com/webclient/version-<clientVersionUpload>-RobloxWebClient/WebClient.wasm
```

`<clientVersionUpload>` is resolved from the **web client** channel:

```
https://clientsettings.roblox.com/v2/client-version/WebClientApp
```

Verified for the current pin (`version-1ef59424f70d4932`): 102,268,042 bytes,
SHA-256 `be370a4446dcfce62635f7e6d271526b15e2099507fb7250b2d3360eacd4a61f`.

Two traps, both verified:

- **`WindowsPlayer` is the wrong endpoint.** Same client version, different
  upload hash (`version-2c6fd5e09aaf4cfa`), and both `WebClient.wasm` and
  `InExperience.rbxm` return **403** on it.
- **`play.roblox.com` HTML contains no version.** It is resolved at runtime by
  the page's own loader. Do not scrape it.

Download, hash, compare, abort on mismatch. Never inspect-then-continue.

## 2. What is inside the wasm (measured on the current pin)

| Metric | Value |
| --- | --- |
| exported symbols | 174,195 |
| `w2c_WebClient_f<number>` function exports | 169,882 |
| named Emscripten runtime exports | 964 |
| import section | 342 entries: 336 from `env` (335 functions + 1 memory), 6 from `wasi_snapshot_preview1` |
| `gl*` env imports | 103 |
| GPU-named env imports | 59 |
| generated C | 32 files, ~2.3 GB on disk, 154,550 functions |

The older "317 imports" figure came from a different generated header. On this
pin the import section has 342 entries; measure it, do not copy the number.

The module is not a clean library with a stable API. It is the whole client
with nearly every function exported under a mangled name, so anything the host
calls has to be found and pinned by name or behaviour and re-verified on every
update. The host currently calls 19 named exports (no `f<number>` hooks at all;
see `ENGINE-UPDATE.md`).

## 3. The JS loader is the contract — read it

`WebClient.js` is served next to the wasm. For the current pin it is
**165,774 bytes, HTTP 200**, SHA-256
`b4dc7434dec6998c3fbf91e7eac93c2b4a1f4ab0f7d37c434f19c3dbe9f2d3a3`.

It builds the import object:

```js
function vn(){
  ...
  var e={env:We,wasi_snapshot_preview1:We};
  return e;
}
```

`We` is the authoritative description of every hook. Measured keys:

| Group | Count |
| --- | --- |
| env function keys | 335 |
| `memory` | 1 |
| WASI functions (shared object) | 7 |
| total | 343 |
| of which `gl*` | 103 |
| of which GPU-named | 59 |
| of which `rbx_wasm_rna_*` | 12 |

That is **exactly** the wasm's import surface, plus the seven WASI functions
that are served from the same object. The JS does not provide extra GPU hooks:
a `grep` over the whole file reports ~90 `wgpu`-looking names because it also
counts wasm exports and internal helpers. Count the object keys, not the file.

The page also fetches `WebClient.fsindex.txt` from the same base URL (HTTP
**200**, **56,239 B**, SHA-256 `8c3b185c…`, header `rbxfsindex 1`) and passes
it to `rbx_fs_load_index`. That file, not `data/meta.json` (403 on this
deployment), is the asset list; `tools/fsindex_to_meta.py` converts its
prefix-compressed records for the host (2,913 assets).

**Read `WebClient.js` whenever you need to know what an import should do** —
return shape, ownership, thread, async behaviour. It is the loader the browser
runs, so it is the only description that cannot drift from the client.

### WebGPU is real; the old f807 bundle removed it

The loader contains `preinitializedWebGPUDevice`, `navigator.gpu`,
`canvas.getContext("webgpu")` in `presentBrowserFrame`, and all 59 GPU hooks.
The client is built with both GL and WebGPU and selects at runtime.

The retired `f807` `WC.h` has **0** GPU names and 273 unique `w2c_env_*` function
names (`memory` excluded; one name, `instance`, is not a wasm import). Diffing
the wasm's 335 env functions against them, 272 match after undoing wasm2c's
`0x5F` mangling. **63 are missing:**

- the **61-import WebGPU surface** — the 59 GPU-named imports plus
  `presentBrowserFrame` and `applyPendingBrowserCanvasResize`;
- two newer web-client hooks, `js_web_client_ms_since_navigation` and
  `js_web_client_wasm_cache_state`, which are present in `WebClient.js` and
  absent from `WC.h`.

So the old compiled engine is GL-only because the `f807` bundle omits the
WebGPU surface, not because the client lacks it. `src/webgpu.c` is a full Dawn
facade with no caller until that bundle is replaced.

The `1ef` generation resolves this: WABT 1.0.42 plus
`tools/patches/0001..0003` emits a `WC.h` with 336 declared imports and 0
missing, including the 61-import WebGPU surface and the two client hooks. The
old bundle's omission was a pipeline/generator artefact, not a wasm2c
limitation. The pinned O3 archives are the `1ef` build — the linux archive's
`include/WC.h` hashes to `d44188d6…` — so the shipped engine has that surface.
See `ENGINE-PRIOR-ART.md` and `ENGINE-UPDATE.md`.

## 4. Does the wasm contain a Luau compiler?

**Yes.** The client compiles scripts at runtime, so the compiler is inside it.

- It is not exported as `luau_compile`; no such symbol exists.
- It is one of the 169,882 unnamed `w2c_WebClient_f<number>` functions, so using
  it means identifying the right one and pinning it per engine version.

The public C host does **not** execute Luau. The executor is a separate build
that consumes the host and engine libraries. The reference implementation is
the Pluto host (`~/pluto-roblox/weblox-windows-host/web_luau.c` and
`luau_bridge.cpp`), which uses a native Luau 0.748 compiler and a
hand-maintained opcode mapping:

```
encode = op * 227, inverse enc * 203
```

plus a `LBC_VERSION_CLASSES` special case and a `v >= 12` proto-size rule. That
mapping must be re-checked on every client update. The target design is the
in-wasm compiler as primary, native as fallback, because it guarantees opcode
and version agreement by construction.

## 5. `WC.h` and the generated C

`wasm2c` emits the C; `WC.h` is the matching header. The host pins the header
hash in `deps/pins.env` as `WC_H_SHA256`.

The generated C is **never edited by hand per platform**. The old `f807` header
needs a clang VFS overlay (`tools/make_overlay.py`) to replace its no-op atomic
stubs; the new `1ef` header declares `wasm_rt_atomic_*` and `src/atomics.c`
implements them, so the new bundle needs no atomic redirect. The overlay is
still used for `--trap-trace`. No released header is modified.

Provenance:

- the old `f807` bundle's generator is **unknown**; its `WC.h` is 63 imports
  short;
- the new `1ef` bundle is generated with WABT **1.0.42** plus
  `tools/patches/0001..0003`, the same 1.0.42 version vendored in `deps/wabt/`;
- measured on `1ef`: 93 s, 32 C files, ~2.3 GB, `WC.h` 288,369 B,
  `WC-impl.h` 8,596,155 B, 342 imports / 336 declared / 0 missing;
- `WC_16.c` (52 MB) compiles with clang in 18 s, 0 errors.

The pinned bundles are the `1ef` output, and the generator that produced them is
reproducible: `tools/wasm2c/CMakeLists.txt` fetches the pinned WABT 1.0.42
release tarball, applies `tools/patches/*.patch`, and `generate-c.yml` refuses
to publish a bundle whose `WC.h` differs from `WC_H_SHA256`. Do not confuse
`data/meta.json` (the client asset index) with the engine release `meta.json`
described in `RELEASE.md`; they are unrelated files with the same name. The
update runbook records the generator, patch hashes and command.

## 6. Updating to a new client build

Do not improvise. Follow [`ENGINE-UPDATE.md`](ENGINE-UPDATE.md): resolve the
version, download and hash the wasm and JS, audit imports with
`tools/wasm_imports.py`, update every pin in one commit, rebuild the engine,
then run `host-smoke` on Linux and Windows plus `host-smoke-macos`.
