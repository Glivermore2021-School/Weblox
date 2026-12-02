# InExperience.rbxm — what it is and how we treat it

Everything below was verified against the live WebClient build. Re-verify when
the pinned client version changes; the concrete values shown are a `1ef`
snapshot, not a property of later clients.

## Source

```
https://setup.rbxcdn.com/webclient/version-<clientVersionUpload>-RobloxWebClient/ExtraContent/models/InExperience/InExperience.rbxm
```

For `version-1ef59424f70d4932`:

| Field | Value |
| --- | --- |
| Size | 15,401,092 bytes (HTTP 200) |
| SHA-256 | `574ab6c1285f825679e0d8b0bf37d730afb23b0576149649e3de8af945d8b876` |

`<clientVersionUpload>` is the same string the engine build uses, so one
resolution serves both the `.wasm` and this file. It comes from
`/client-version/WebClientApp`; **not** `WindowsPlayer`, whose hash 403s on
`webclient/` assets.

## Container format

The `.rbxm` is a normal binary Roblox model file, except that its chunk
payloads use **zstd**, not LZ4. zstd magic `28 b5 2f fd` appears in place of
the classic compressed chunk header. A reader must handle both:

- classic: `LZ4` compressed chunk
- modern: zstd frame

Use `rbx-dom` (or `rbx_binary`); do not hand-roll a second parser. The file
also carries `SIGU`/`SIGN` chunks (model-level signatures), separate from the
per-script signatures below.

## What is inside

41,210 instances:

| Class | Count |
| --- | --- |
| `ModuleScript` | 38,325 |
| `Folder` | 2,877 |
| `StringValue` | 6 |
| `LocalizationTable` | 2 |

**All 38,325 `ModuleScript.Source` values are compiled Luau bytecode. Zero
contain plaintext Lua source.** Total source payload: 72,395,073 bytes.

That is the single most important fact: there is nothing to decompile and
recompile at build time. The file ships binaries.

## Bytecode layout of each `Source`

All 38,325 payloads share one structure:

```
[0..8)      8-byte wrapper, constant across every script: 52 7a 10 4a 5b 32 09 e0
[8..)       Luau bytecode, version 14, types version 3
            header, string table, userdata types, proto table
[..]        varint main-proto id
[-24..0)    24-byte signature trailer
```

Counts:

- 38,307 payloads have a 1-byte main-proto varint
- 18 payloads have a 2-byte varint (147 protos total across those)

The signature trailer matches the profile published in
[`lfdyn/RobloxBytecodeSigner`](https://github.com/lfdyn/RobloxBytecodeSigner)
(profile `0.742.0.7421053`) for every script:

```
t[16+i] ^ t[i] == 70 18 17 74     (key 0x74171870)
t[20+i] ^ t[i] == 32 c4 6a 01     (marker 32 c4 6a 01)
```

A 100% match across 38,325 scripts confirms the trailer is a key-derived
signature, not a payload hash, so **any edit to the bytecode invalidates it**
unless the private key is available.

## What that means

1. **Never rewrite the InExperience sources.** Editing a script means forging a
   signature we cannot produce. The signer project states that signing was
   patched in newer builds and that a workaround is sold; the key is not
   public. Do not build a design that depends on it.
2. **Load the file as-is.** The engine's loader accepts its own signed
   payloads. Feed it the untouched `.rbxm` (or untouched `Source` bytes).
3. **Keep host-queued scripts separate.** The reference Pluto host runs them
   through `web_luau.c` and `weblox_luau_verify_bytecode`, which bypasses
   `f109289` only while `g_bypass_verify` is set. Do not widen that bypass to
   engine-internal loads; engine loads never set the flag and do not need it.
4. **The 8-byte wrapper** `52 7a 10 4a 5b 32 09 e0` is constant across every
   script in this build. It is not stock Luau bytecode; its meaning is not
   established. Treat it as an opaque prefix and preserve it byte-for-byte.

The public C host (`~/Weblox`) does not load InExperience or execute Luau; it
is a runtime host. These constraints apply to any executor built against the
host, including the Pluto worked example (`f807`, Windows-only; not a copy
source).

## Re-validation checklist

When the pinned client changes, re-run:

1. download the `.rbxm`, record size + SHA-256 here
2. parse instance counts and confirm every `ModuleScript` source still starts
   with the 8-byte wrapper followed by a v14/types3 Luau header
3. verify the 24-byte trailer still resolves to key/marker at the same offsets
4. confirm the wrapper bytes are unchanged

If any of those fail, this document is stale — update it before changing code.
