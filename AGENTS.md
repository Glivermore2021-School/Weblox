# AGENTS.md — rules for AI agents

Read this before changing anything on `host-c`.

## Documentation duty (non-negotiable)

**Every durable finding goes into a file in the same change.** Not in the final
message, not "later".

1. **`README.md`** — always. It carries the layout, the build, and a running
   Findings section. A new version, hash, URL, measured time, limit or gotcha
   gets an entry there.
2. **A file under `docs/`** — when the finding needs more than a line. Link it
   from the README.
3. **Both** — README gets the one-liner and the link; the doc gets the detail.

If a finding contradicts text that is already written, **fix that text** and say
in the commit what was wrong. Do not leave a correction under a wrong paragraph.

## Never invent facts

Every version, hash, size, duration and URL here was measured. If something is
unknown, write "unknown" and how to find out. If a number came from an older
build, say which build.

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
- **Read `WebClient.js` before changing an import.** It builds the
  `importObject` and is the only description of a hook that cannot drift from
  the client.
