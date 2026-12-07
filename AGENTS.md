# AGENTS.md — rules for AI agents

Read this before changing anything on `main`.

## Core goal: full browser parity

This host exists to run the Roblox web client (`WebClient`) outside the browser.
The target is a **1:1 replica** of the browser experience: identical visuals,
identical audio, identical functionality. Any feature the browser has (rendering,
sound, input, networking, UI, accessibility, etc.) must work here the same way.
When in doubt about whether something matters, assume it does — the browser is
the spec. Do not treat "not ported yet" as "not needed"; treat it as "not done".

## Before you start

## Before you start

Get a working understanding of the docs before touching code — not all of them
front to back, but the ones that own the area you are about to change. At
minimum read this file and `docs/FINDINGS.md`.

| If you are touching | Read first |
| --- | --- |
| imports, asm consts, hooks | `docs/ENGINE-SOURCE.md` §3 |
| engine pin, generated C | `docs/ENGINE-UPDATE.md`, `docs/ENGINE.md` |
| host package, release | `docs/RELEASE.md`, `docs/HOST-PARITY.md` |
| workflows, pins | `docs/CI.md` |
| guest memory, fibers, threads | `docs/ARCHITECTURE.md` |

If a doc contradicts what you find, fix the doc in the same change.

## Documentation duty (non-negotiable)

**Every durable finding goes into a file in the same change.** Not in the final
message, not "later".

1. **`docs/FINDINGS.md`** — always for findings. It carries the running log
   of measured findings. A new version, hash, URL, measured time, limit or
   gotcha gets an entry there.
2. **`README.md`** — layout, build, and a one-line pointer to each finding
   that should be visible from the README. New findings get a one-liner here.
3. **A file under `docs/`** — when the finding needs more than a line. Link it
   from the README.
4. **Both** — README gets the one-liner and the link; the doc gets the detail.

If a finding contradicts text that is already written, **fix that text** and say
in the commit what was wrong. Do not leave a correction under a wrong paragraph.

## Never invent facts

Every version, hash, size, duration and URL here was measured. If something is
unknown, write "unknown" and how to find out. If a number came from an older
build, say which build.

Every versioned fact also names the build it came from and is treated as a
snapshot. A new client update can change imports, asset sizes, hashes and
timings; docs must say so rather than presenting one build's numbers as a rule
of "the engine".

This applies hardest to endpoints and limits. A URL is only "the endpoint" once
a real request returned the expected payload — record the status code and byte
count next to it. A limit is only a limit once a build actually hit it.

## Where things live

| Topic | File |
| --- | --- |
| Host structure, guest boundary, fibers, optional backends | `docs/ARCHITECTURE.md` |
| Engine pins, build, symbol limits | `docs/ENGINE.md` |
| **Per-client update procedure — read before an engine bump** | `docs/ENGINE-UPDATE.md` |
| What is inside the wasm and the JS loader contract | `docs/ENGINE-SOURCE.md` |

## Release duty (non-negotiable)

Whenever the host is production-ready for the current engine version (all
platforms pinned in `deps/pins.env`, `host-smoke` green on all six), run
`build-host.yml` with `publish=true` so the runnable bundles
(`weblox-<platform>.tar.zst`) and SDK packages (`host-<platform>.tar.zst`)
are attached to the engine release tag. Non-developers download the runnable
bundle; developers download the SDK. Do not leave a release without runnable
bundles for any platform that has a pinned engine archive.
| Import surface, backend choices and WebGPU caveat | `docs/IMPORTS.md` |
| Workflows and dependency pinning | `docs/CI.md` |

## Hard constraints

- **Never edit generated C or `WC-impl.h`.** Fixes go through the clang VFS
  overlay (`tools/make_overlay.py`) or the workflow, never into the released
  source.
- **No import indices.** Imports bind by name from `WC.h`. Generated stubs are
  the fallback, and a stub that fires names itself.
- **No hardcoded guest addresses.** All access goes through `guest_ptr` /
  `guest_str` in `src/guest.h`.
- **Do not use `WindowsPlayer` to resolve the web client version**, and do not
  scrape `play.roblox.com`. See `docs/ENGINE.md`.
- **Do not commit secrets, session cookies or captured traffic.** The
  authenticated cookie used for manual inspection lives outside the repo.
- **Keep `source` mode working.** It is the validation gate for every
  generated-C change and for the VFS overlay. Windows uses the static archive
  now; source is no longer the only Windows path.
- **Read the loader before changing an import.** The pinned loader builds the
  `importObject` and is the only description of a hook that cannot drift from
  the client. The filename is not a stable interface: `WasmPlayer.js`
  currently names `WebClient.js` and `WebClient.wasm`; read the bootstrap each
  update instead of hardcoding the name. The loader also holds the `Gr`
  asm-const closure table; those numeric keys change every build
  (`docs/ENGINE-SOURCE.md` §3).
- **Reference order.** The pinned `WebClient.js` and wasm are authoritative for
  that build. W3C/WHATWG and Chromium/Blink source are the reference for
  behavior the JS delegates to the platform, pinned to a revision. Pluto is a
  worked example from `f807`, Windows-only: **never copy it 1:1**; re-derive
  signatures, asm-const keys and behavior on every client update.
