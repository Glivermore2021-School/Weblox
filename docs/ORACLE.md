# The Chrome oracle

The host reimplements what the browser gives the engine: imports, atomics,
fibers, WebGPU, WebTransport. When the two disagree, the browser is right.
Chrome runs the pinned `WebClient.wasm` under V8, so it is the only oracle this
project uses. It is a reference, not a dependency: nothing from Chrome is
linked, shipped or copied into `src/`.

The Deno client that used to be described in `RENDERING.md` is **retired**
(2026-12-05). `build/deno-old/` is out of tree, was never a build input, and is
not consulted for new work. It is older than the pinned client, so it cannot
answer questions about 0.749. Chrome can.

## What it answers

- Whether the page is allowed to start at all: the client's own gate is the
  `guac-v2/v1/playtest-access` fetch, which redirects unless the reply is
  `{"hasAccess": true}`. `tools/cdp_join.py` fulfils that request with
  `Fetch.fulfillRequest`; no extension is loaded.
- Which renderer the live client picks (`FFlagWasmPreferWebGPU=True` in 0.749).
- Which imports the engine actually calls, in what order, with sample
  arguments, and what it expects back.
- Where the join really happens: measured 2026-12-03, it is a **worker's**
  `POST https://gamejoin.roblox.com/v1/join-game`; the page session never sees
  it. A page-only trace misses the join.
- Every HTTP request, WebSocket and WebTransport the page and its workers open,
  with status codes and byte counts.

## Running it

```sh
python3 tools/cdp_join.py --place-id 1818 --duration 100
python3 tools/cdp_join.py --attach --port 9222 --duration 60
```

`--attach` drives a Chrome already listening on `--port` and leaves it running;
use it after a person has logged in. Without `--attach` the script launches
Chrome with its own profile (`/tmp/cdp-profile`), and `--keep` leaves it up.

Other flags: `--cookie-file` (default `~/mizg.txt`), `--chrome`, `--url`,
`--fresh` (delete the profile first), `--chrome-arg` (repeatable). Requires the
`websockets` Python package.

The cookie is read from the file and never printed or written. Keep it outside
the repository; never commit it, a session cookie or captured traffic.

Chrome needs a working WebGPU adapter or the page stops at
`[WasmPlayer] startup failed: ... did not provide a WebGPU adapter.` On this
box that means Chrome's Vulkan backend — measured 2026-12-03 on Chrome 158 /
Mesa 25.0.7. Extra switches go through `--chrome-arg`.

## Outputs

| File | Contents |
| --- | --- |
| `/tmp/cdp-rbxlog.json` | page instrumentation: imports/exports called, wasm loads, HTTP, WebSocket, WebTransport, console, errors |
| `/tmp/cdp-workers.json` | every attached worker realm's own record; the engine's network thread is one, and `connect_js` only appears here |
| `/tmp/cdp-net.json` | all network from every realm, plus targets and navigations |
| `/tmp/cdp-console.log` | page console as timestamped lines |
| `/tmp/cdp-chrome.log` | Chrome's own stderr |
| `/tmp/cdp-final.png` | screenshot at the end of the run |

The summary printed at exit lists imports called (unique count and first call
time), exports called, wasm loads, ws/wt and errors. Compare that against the
host's `[imp ]`/`[trace]` output and the engine log, not against memory.

## Rules of evidence

- A result is a real response or console line with a timestamp, a status code
  and a byte count. "The page probably does X" is not a result.
- A page behaviour is not proof the host matches it. The host has to reproduce
  it, and the reproduction is the finding.
- Chrome is not an oracle for host-only state: fiber stack windows, guest
  addresses, the import ring. Those are measured in the host.
- If Chrome and the host disagree, change the host. Do not add a fallback that
  hides the difference; a stub that claims success is the failure mode this
  repository avoids.

The rendering gate (a visible WebGPU frame, then an unmeasured no-adapter
platform) is in [`RENDERING.md`](RENDERING.md). The surface diff used during an
engine update is `tools/engine_diff.py`, wired into
[`ENGINE-UPDATE.md`](ENGINE-UPDATE.md).
