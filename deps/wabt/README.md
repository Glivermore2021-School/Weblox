# WABT 1.0.42 wasm2c runtime (vendored)

Copied from the WABT 1.0.42 release source tarball (`wasm2c/`), SHA-256
`a76cda3c174a43097863a07fc0b0c202f770f53e21806ea2636f167d1ffb1e30`, then
patched locally:

- `wasm-rt-impl.c` — `wasm_rt_trap(WASM_RT_TRAP_UNALIGNED)` logs and returns,
  because the generated atomic helpers perform the x86 access after the call
  (2026-12-03).
- `wasm-rt.h` — `wasm_rt_trap` is **not** declared `WASM_RT_NO_RETURN`, because
  that attribute made the compiler discard the return and abort (2026-12-04).
  Upstream 1.0.42 and `main` still mark it `WASM_RT_NO_RETURN`
  (`wasm2c/wasm-rt.h:640`, checked 2026-12-04); there is no upstream fix to
  adopt yet.

`WC.h` includes `wasm-rt.h` and `wasm-rt-exceptions.h`. The host must see the
same `wasm_rt_shared_memory_t` layout as the prebuilt engine library, so these
headers are pinned rather than taken from WABT master (which differs).

The C files are compiled into the host only on platforms whose engine library
does not export the `wasm_rt_*` symbols, and into every prebuilt engine archive
by `build-engine.yml`.

On a WABT update, re-apply both patches or drop them if upstream makes
unaligned traps recoverable; then rebuild all engine bundles and update
`deps/pins.env`.
