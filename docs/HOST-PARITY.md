# Host parity: Pluto (Windows) → Weblox (cross-platform C)

The original host lives in `~/pluto-roblox/weblox-windows-host` (C/C++, Win32)
with a WPF UI in `weblox-ui`. The Weblox C host is the cross-platform rewrite.
This file records what carried over, what is intentionally absent, and what is
actually missing before `build-host` can exist.

## Module map

| Pluto module | Weblox equivalent | State |
| --- | --- | --- |
| `web_input.c` (Win32 input) | `window_sdl.c` (SDL3) | ported |
| `asset_http.c`, `web_fetch.c`, `assets.c` | `http.c`, `fetch.c`, `fs.c`, `vfs.c` | ported |
| `opfs.c` | `opfs.c` | ported |
| `fibers.c` | `fibers.c` (minicoro) | ported |
| `atomics.c` | `atomics.c` + `futex.c` + VFS overlay | ported |
| `mailbox.c`, `workers.c` | `mailbox.c`, `thread.c`, `deferred.c` | ported |
| `host_info.c` | `host_info.c` | ported |
| `lifecycle.c` + `build.py` | `main.c`, `prepare.c`, CMake | ported |
| `web_transport.c` + Rust helper | `webtransport.c` (ngtcp2/nghttp3) | replaced |
| `weblox_overlay.cpp` | — | not ported |
| `web_audio.c` | — | not ported |
| `web_video.c` | — | not ported |
| `web_games_api.c` | — | not ported |
| `web_ipc.c` | — | not ported |
| `web_luau*.c`, `luau_bridge.cpp` | — | intentionally separate |
| WPF `weblox-ui` | — | not part of the public host |

## What "not ported" means

`WC.h` contains **zero** audio, video, luau and overlay imports. Those Pluto
modules therefore do not satisfy wasm imports; they implement engine **exports**
or host-side services called through other mechanisms. A missing `.c` file is
not automatically a missing import.

The honest check is:

1. list the Pluto module's exported functions and the imports it satisfies;
2. grep the generated `WC.h` and the engine export list for them;
3. only then call it a gap.

Do not port a 6,000-line module on the assumption that its filename is a
feature the host needs.

## Deliberate exclusions

- **Luau / executor.** The public host has no Lua dependency. Script execution
  is an add-in built against the engine's own Luau API; the executor is a
  separate private build that consumes the host and engine libraries
  (`docs/ARCHITECTURE.md`, `docs/RELEASE.md`).
- **WPF UI.** `weblox-ui` is Windows-only C#. It is an executor shell, not a
  renderer; the game's own UI is drawn by the engine.

## The actual gap: there is no host package

`build-host` is missing because the host has no distributable shape yet, not
because the runtime is empty. `CMakeLists.txt` currently builds one executable
(`weblox`) and has no `install()` rules, no `webloxhost` library target, no
`weblox.pc`, and no `meta.json`. `docs/RELEASE.md` describes all four as
required.

That is the next concrete piece of host work:

1. split the host sources into a `webloxhost` static library (everything except
   `main.c`) and keep `weblox` as the pre-linked binary;
2. add `install()` rules for headers, the library and `weblox.pc`;
3. generate `meta.json` recording the engine version, ABI, compiler and opt
   level;
4. add `.github/workflows/build-host.yml` that produces
   `host-<platform>.tar.zst` and `weblox-<platform>.tar.zst`;
5. link the result on all three platforms before calling it a release.

Until then, `host-smoke` is the only proof the host works, and it proves a
static link + smoke test, not a playable client.

## Port order, when the time comes

1. package the existing host (above) — no new features, just a linkable shape;
2. verify a consumer can link `host.a` + `engine.a` with `weblox.pc`;
3. port `web_audio.c` / `web_video.c` only after proving the engine calls them
   on the native path;
4. `web_games_api.c` / `web_ipc.c` are join/telemetry plumbing; confirm against
   the JS loader before porting;
5. the executor stays out of the public release.
