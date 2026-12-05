# WABT 1.0.42 wasm2c runtime (vendored)

Copied from the WABT 1.0.42 release source tarball (`wasm2c/`), SHA-256
`a76cda3c174a43097863a07fc0b0c202f770f53e21806ea2636f167d1ffb1e30`, then
patched locally:

- `wasm-rt-impl.c` — adds a weak `weblox_wasm_trap_notify(code)` call at the
  top of `wasm_rt_trap`, before the unwind, so the host can dump its import
  ring at the fault site (2026-12-05).  The return for
  `WASM_RT_TRAP_UNALIGNED` that lived here from 2026-12-03 to 2026-12-05 is
  **removed**: V8 rejects those accesses, so a faithful host traps.
- `wasm-rt.h` — `wasm_rt_trap` is `WASM_RT_NO_RETURN`, as upstream 1.0.42 and
  `main` (`wasm2c/wasm-rt.h:640`).

`WC.h` includes `wasm-rt.h` and `wasm-rt-exceptions.h`. The host must see the
same `wasm_rt_shared_memory_t` layout as the prebuilt engine library, so these
headers are pinned rather than taken from WABT master (which differs).

The C files are compiled into the host only on platforms whose engine library
does not export the `wasm_rt_*` symbols, and into every prebuilt engine archive
by `build-engine.yml`.

On a WABT update, re-apply the hook (or drop it if upstream grows an equivalent
callback), then rebuild all engine bundles and update `deps/pins.env`.
