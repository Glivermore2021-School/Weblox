# Asset fetching: what the page does, what this host does

All numbers below were measured on 2026-12-06 with
`version-aef21dbbee1e453e` (0.749), place 1818, the full live settings blob and
`fflagWasmPreferWebGPU=True`, on `build-local` (O0 static, Dawn, llvmpipe).

## The page's shape

The 0.749 `WebClient.js` implements both fetch imports as promises:

```js
// js_fetch_file (385 B)
return fetch(t, {signal: i.signal}).then(function (o) {
  return o.ok ? o.arrayBuffer().then(...) : -1;
});

// rbx_futex_wait_main_jspi -> handleAsync(async () => { ... Atomics.waitAsync ... })
```

`__asyncjs__` imports are wired through `Asyncify.handleAsync`, and the futex
bridge is the JSPI import `rbx_futex_wait_main_jspi`. With JSPI/Asyncify an
*awaited* import suspends the wasm stack and returns to the JS event loop: the
frame keeps running, many fetches stay in flight, and the caller resumes when
the promise settles.

## This host's shape (updated 2026-12-06)

The pinned `WC.h` has no JSPI and no Asyncify import, but the host has a
stack-switching mechanism of its own: the minicoro fibres already used for
`rbx_futex_wait_main_jspi`. Since 2026-12-06 both fetch imports use it:

- `js_fetch_file` → `weblox_http_get`: the request is queued on one
  process-wide `CURLM*` served by a single I/O thread, and the **calling fibre
  parks** until the job completes. The host pump keeps running callbacks and
  turns instead of sitting in `curl_easy_perform`.
- `emscripten_start_fetch` queues a job and returns immediately; its completion
  is delivered by `weblox_http_pump`, like a browser XHR task.

At most **12** transfers are active at once (`HTTP_MAX_ACTIVE`), and one pump
finishes at most **8** completed jobs (`HTTP_FINISH_BUDGET`); extra requests
wait in the pending queue. A call made on the native host stack (the join
prefetch and `prepare`, before any fibre exists) still waits on a condition —
there is no stack to suspend there.

Measured 2026-12-06, place 1818, `build-local`:

- Cold content cache (`WC_CONTENT=/tmp/wc-empty`), 30 s: joined,
  `FETCHSTATS parks=78 blocks=1`, **63** `js_fetch_file` calls, **0** local
  hits, 9 `[http] suspending a fibre` lines. The one block is the join prefetch.
- Warm cache, 90 s: `FETCHSTATS parks=0 blocks=1`, `RUN_TURNS=558486`,
  `presents=3079` — the warm join does not touch the network through this path.

One limit remains: a fetch awaited **inside the single rAF turn** parks that
turn root, and `weblox_deferred` still refuses to start another engine turn
while a turn root is parked (the 2026-12-05 re-entrancy guard). The cold run's
78 parks were on engine workers, not the turn; which imports can run on main in
0.749 is not measured, so a main-thread asset await may still pause frames.

## What was wrong, and what it cost

### 1. A fresh TLS handshake per asset

`weblox_http_get` and `w2c_env_emscripten_start_fetch` called
`curl_easy_init()`/`curl_easy_cleanup()` per request. libcurl keeps its DNS
cache and connection pool *on the handle*, so every asset opened a new
connection. The first 7.5-minute join logged **582** asset GETs, about 1.3/s.

Fix: one handle per thread, `curl_easy_reset` between requests, so the
connection cache survives. `WC_HTTP_FRESH=1` keeps the old behaviour, which
makes an A/B possible from one binary. Two 60 s joins, same binary:

| | fresh handle | reused handle |
| --- | --- | --- |
| timed fetches | 151 | 358 |
| mean | 697 ms | 216 ms |
| median | 607 ms | 147 ms |
| p95 | 1076 ms | 674 ms |
| max | 2588 ms | 1165 ms |
| HTTP 200 responses in 60 s | 54 | 244 |

(Both runs joined. `[http] -> code bytes in N ms` and
`[http] GET url -> bytes in N ms` were added for this.)

### 2. The disk mirror could never write a file

`weblox_fs_write_file` opened the target with `fopen(path, "wb")` and did not
create the parent directory. `data/content` does not exist in a checkout, so
every mirror write failed and returned 0 without a message: **0**
`[fetch] cached` lines across 100+ `js_fetch_file` calls, and no `data/content`
after an hour of play. So every launch re-downloaded everything, which is the
part of "still very slow" that was ours.

Fix: create the parent directories first (`fs.c`). A 40 s run now writes
**95 files, 75 MB**; the next launch served **96** files locally
(`[fetch] local hit`, 72.9 MB) instead of fetching them.

### 3. The mirror key included the per-join token

CDN URLs carry `?__token__=exp=…~hmac=…` (contentdelivery) or
`?encoding=zstd&version=1&__token__=…` (fts), and the token differs every join.
Keying the mirror by the whole URL would file each join's copy under a new
name. The key is now the path only (`resolve_url_path`), which is what
identifies the bytes. This is a code fact, not a measured hit rate: the mirror
was not writing at all before fix 2.

### 4. The engine's own GETs were never cached

Textures and meshes do not come through `js_fetch_file`; the content provider
uses `emscripten_start_fetch`. Nothing cached those, so a run with the content
mirror already warm still made **86** CDN GETs in 40 s. Chrome answers those
from its HTTP cache.

Fix: `weblox_fetch_cache_put/get` cache 200 GET responses for
content-addressed CDN paths only (`*.rbxcdn.com`, `contentdelivery.roblox.com`),
payload plus the response headers in a `.hdr` sidecar, replayed through the same
`finish_fetch` path as a network response. Measured in a 45 s run after one
populating run: **295** disk hits (`[http] disk hit`) and **92** `js_fetch_file`
local hits; a redirect to a non-CDN host or a non-200 is not cached.

### 5. Preloading the patch model without its checksum broke the join

`preload_models` stages `InExperience.rbxm` and `InExperience_checksum` from
the content mirror. With the mirror now actually written, it found the
15,714,082 B `.rbxm` but not the 128 B checksum, and the engine logged:

```
getCachedPatch: loading patch throws exception: Unrecognized format: \xd8y{… << file header
Error: Error loading core scripts
[def] main_loop_iteration trapped: Uncaught exception
```

The client then never presented a frame (`presents=0`). Reproduced twice with
the cache present and not at all with `data/content` moved aside, so the cache
was the trigger, not a bad join. The cached `.rbxm` itself was valid
(`<roblox!`, 15,714,082 B). The preload is now all-or-nothing: unless both
files are on disk, neither is staged and the engine fetches what it needs.

### 6. One `curl_easy_perform` per fetch (fixed 2026-12-06)

Before the pool, every fetch import was a blocking C call on the calling
thread: `js_fetch_file` → `weblox_http_get` → `curl_easy_perform`, and
`emscripten_start_fetch` → `curl_easy_perform` with the completion queued for
`weblox_http_pump`. `gdb -p` during a join put one worker in
`curl_multi_poll`/`poll` while thread 1 sat in `webgpu_present`; the problem was
not where curl ran but that **the waiting was synchronous**, one transfer per
worker.

Fix: one process-wide multi handle, one I/O thread, fibre parking (above). The
cold-cache 30 s run that used to serialise its 63 asset fetches now reports
`parks=78 blocks=1` and joins.

### 7. The completion ring dropped 64 responses per join

`MAX_CBS` was a fixed 64-entry thread-local ring. The join's asset burst
overflowed it: **64** `completion queue full, dropping fetch=…` lines in a 45 s
run (65 in an earlier one). A dropped completion is a response the guest waits
for forever. The ring grows on demand now (cap 65,536 per thread); the same
45 s run logged **0**.

## What still differs from Chrome

- The concurrency is **12 native transfers on one I/O thread**, not the
  browser's per-origin HTTP/2/3 connection pool with the network process's own
  scheduler. A 60 s join still made hundreds of small GETs; the disk cache is
  what keeps most of them off the network.
- Completion runs on the pump, not as a browser task on the JS event loop. A
  fetch awaited from the single rAF turn still holds the next turn while its
  root is parked (see the limit above); worker fetches do not.
- Chrome's `presentBrowserFrame` never waits for the display. A native FIFO
  surface did, for ~1 s at a time; the surface is now **Mailbox** by default
  (measured in [`RENDERING.md`](RENDERING.md)).

Stackful suspension is no longer the gap; it was closed by the fibre pool on
2026-12-06.

## Reading `BENCH`

`BENCH` now ends with `stall_ms=… stalls_over_250ms=… presents=…`: the longest
gap between presented frames after the first, and how many gaps exceeded
250 ms. `presents` is the engine's `presentBrowserFrame` count, not its draw
count — one run ended at `draws=1603, command_buffers=43, submits=1,
presents=42`, and present totals across otherwise identical 25–60 s runs ranged
from 19 to 2,193, so treat `stall_ms` as "how long the screen did not change"
and do not compare `presents` between runs.

## Reproducing

```sh
cd build-local
# A/B connection reuse, same binary
WC_SETTINGS=/tmp/wcsettings-webgpu.json WEBLOX_RUN_MS=60000 ./weblox --place-id 1818 2>&1 | tee /tmp/reuse.log
WC_HTTP_FRESH=1 WC_SETTINGS=/tmp/wcsettings-webgpu.json WEBLOX_RUN_MS=60000 ./weblox --place-id 1818 2>&1 | tee /tmp/fresh.log
grep -o 'in [0-9]* ms' /tmp/reuse.log | awk '{print $2}' | sort -n | ...
```

Cache counters: `grep -c '\[fetch\] cached\|\[fetch\] local hit\|\[http\] disk hit'`.
Cache location: `WC_CONTENT` (default `data/content`), versioned by the asset
base URL, payload plus `.hdr` sidecars.
