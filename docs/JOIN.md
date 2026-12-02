# Game join: the loader contract, the host pre-join, and the black frame

Measured 2026-12-02 against `version-1ef59424f70d4932`, Linux x64, Mesa Intel
UHD 620, live `WebClientApp` settings. Nothing in this file is inferred from a
previous client build.

The final section is a separate 0.749 O0 measurement against
`version-aef21dbbee1e453e` on the same machine. It supersedes the 1ef result
only where it says so.

## Draft-02 is the client contract, not a server admission rule

Roblox's served clients are **draft-02**. Chrome's QUICHE client, which the
public-beta `WebClient.js` reaches through native `WebTransport`, still offers
only `kDraft02`; the values below are from draft-ietf-webtrans-http3-02
sections 3.1, 3.3 and 6 and Chromium's QUICHE client. qdmux does **not** reject
another draft at CONNECT: measured 2026-12-02 on a fresh join, the same
`/wt?X-Rbx-Capabilities=<caps>` request returned `:status 200` with draft-02
SETTINGS (`0x2b603742=1` plus `sec-webtransport-http3-draft02: 1`), with
draft-07 SETTINGS (`0xc671706a=1`, no draft header), and with no WebTransport
SETTINGS at all. `/wt?cap=<caps>` returned **400**. The path is parsed; the
draft is not. Use Chrome's draft-02 shape anyway, because that is what the
shipped client sends.

| Item | Value |
| --- | --- |
| `SETTINGS_ENABLE_WEBTRANSPORT` | `0x2b603742` = 1, **both directions** |
| `SETTINGS_ENABLE_CONNECT_PROTOCOL` | `0x08` = 1 |
| `SETTINGS_H3_DATAGRAM` | `0x33` = 1 |
| CONNECT request | `:method CONNECT`, `:scheme https`, `:authority`, `:path`, `:protocol: webtransport`, `sec-webtransport-http3-draft02: 1` |
| CONNECT response | 2xx plus `sec-webtransport-http3-draft: draft02` |
| streams | unidirectional type `0x54`, bidirectional signal `0x41` |
| datagram | RFC 9297 quarter-stream-id framing |

Chrome's
`net/quic/dedicated_web_transport_http3_client.cc` lists only
`WebTransportHttp3Version::kDraft02` as locally supported (draft-07 is behind
`kEnableWebTransportDraft07`), and sends exactly the `:protocol` and
`sec-webtransport-http3-draft02` headers above. The public-beta `0.749`
`WebClient.js` (171,077 B) does not build those headers itself: it calls the
browser's native `new WebTransport(url, …)`, so Chrome's draft-02 client supplies
them. The beta did **not** move to draft-07 or draft-16.

The old-engine `pluto-roblox` tree agrees on the transport shape:
`pluto-headless/src/proto/rbx_transport.cpp:build_qdmux_url` builds
`https://<token>-<machine>-<port>.<udmux+1>.qdmux.roblox.com:<NetStackPort>/wt?X%2DRbx%2DCapabilities=<caps>&X-Rbx-Close-Reason=<reason>`
and drives it with a draft-02 `wtransport` helper over a pipe. That layer is
engine-version independent, so it is useful as a cross-check; its engine glue
and Windows-only bridge are not.

The Deno host on `origin/alcohol/experiment/wasm2c`
(`client/page/draftwt.ts`) hand-rolls this stack over `Deno.connectQuic` and
sends all of `0x08`, `0x33`, `0xffd277`, `0xc671706a`, `0x2b603743` and
`0x2b603742`, because Deno's built-in WebTransport cannot add the draft-02
request header.

**nghttp3 is not a draft.** Pinned `nghttp3` 1.19.0 implements RFC 9114 and
RFC 9204, plus RFC 9220 extended CONNECT and RFC 9297 datagrams. It is not a
WebTransport implementation and has no draft version of its own: the draft-02
SETTINGS, CONNECT headers and stream framing in `src/webtransport.c` are the
host's. nghttp3 has no WebTransport session layer and no API for custom
SETTINGS (upstream issue #501). The host
now sends `:protocol: webtransport` and `sec-webtransport-http3-draft02: 1` and
sets `enable_connect_protocol`/`h3_datagram`, but it cannot yet emit
`SETTINGS_ENABLE_WEBTRANSPORT` through nghttp3. Finishing draft-02 needs either
a patched nghttp3 settings writer or the hand-rolled H3 layer the Deno host uses.

## What the engine does not do

The `1ef` engine does **not** call `gamejoin`. The page's `GameLaunch` bundle
does the join and then hands four values to `WasmPlayer` through
`__wasmDevSettings`:

| Key | Value |
| --- | --- |
| `JoinScript` | `JSON.stringify(joinScript)` — the `joinScript` **object**, not the response wrapper |
| `JoinTicket` | the response's top-level `joinTicket` **object** (`{SerializedClientFields, EncryptedServerFields}`, 7,690–7,710 B in the 2026-12-02 replies) |
| `JobId` | the response's top-level `jobId` |
| `AuthenticationTicket` | the response's `authenticationTicket` (absent/empty in the measured replies) |
| `joinScriptUrl` / `JoinScriptUrl` | the response's one-shot `Join.ashx` URL; the host adds both spellings, but the 0.749 engine never fetched it (see below) |

`src/prepare.c` now performs that handoff in `weblox_prepare`, before
`set_preloaded_flags`, when `WC_COOKIE_FILE` or `WC_COOKIE` is set. It also
calls `set_authenticated_user_id(UserId)` when the joinScript carries one. The
cookie is read only by `src/http.c:cookie_value()`; it is never logged.

`set_launch_params` is **not** part of a normal join: the 0.749
`WasmPlayer.js` passes it only for a deep-link `launchJson`
(`userId`, `launchData`, `gameInstanceId`, `accessCode`, `linkCode`, `placeId`).
The host does not call it for the gamejoin handoff.

## The measured request

```
POST https://gamejoin.roblox.com/v1/join-game
Content-Type: application/json
Accept: application/json
User-Agent: <WC_USER_AGENT, default Chrome/142-shaped desktop UA>
rbx-user-agent: <WC_RBX_USER_AGENT, default Roblox/Web>
Origin: https://play.roblox.com
Referer: https://play.roblox.com/

{"placeId":1818,"isTeleport":false,"gameJoinAttemptId":"<uuid4>",
 "browserTrackerId":"","playSessionId":"<uuid4>","joinAttemptOrigin":"PlayButton"}
```

Measured replies: **HTTP 200, 8,804–8,814 B** on the earlier four attempts
(2026-11-29) and **14,139 B** on 2026-12-02, `status=2`, `joinScript`
**4,625–4,649 B**, `jobId` a 36-character GUID string, `joinTicket` an object
of 7,690–7,710 B, `authenticationTicket` **absent/0 B**. The earlier notes
called `joinTicket` a 0–2 B string because `yyjson_get_str` was used on an
object; that was a measurement error, corrected 2026-12-02.

`POST https://gamejoin.roblox.com/v1/join` is **404**; the endpoint is
`/v1/join-game`.

### Draft status upstream (checked 2026-12-02)

`draft-ietf-webtrans-http3-17` (2026-11-02) is the current IETF revision and is
in WG Last Call. Browser support is not the latest revision:

| Client | WebTransport-over-H3 draft |
| --- | --- |
| Chrome / Chromium (QUICHE) | draft-02 only (`kDraft02`; draft-07 is behind `kEnableWebTransportDraft07`) |
| Firefox | draft-02 |
| Safari 26 | draft-07 |
| IETF latest | draft-17 |

Roblox's Web Play client constructs the browser's native `WebTransport`, so on
Chrome it speaks **draft-02**. That is why this host targets draft-02; a
draft-17 implementation would not match the client the server is built for, and
nghttp3 has no WebTransport framing at all, so the draft choice is entirely
ours. The CONNECT probe (measured 2026-12-02) showed qdmux answering
`:status 200` for draft-02, draft-07 and no WebTransport SETTINGS, so the server
does not enforce a draft at CONNECT. End-to-end data flow on any draft is still
unmeasured because the client connect has not run yet.

### `gameFqdn`

With `rbx-user-agent: Roblox/Web` the joinScript carries a server-allocated
`gameFqdn`; the host preserves it (`src/http.c:patch_join`). Measured
2026-12-02 with a Chrome UA and `Roblox/Web`: places 1818, 189707 and 920587237
all returned `status=2` and a real `…qdmux.roblox.com` fqdn. `Roblox/Darwin`
and `Roblox/WinInet` return `status=2` with `gameFqdn=null`; no `rbx-user-agent`
returns `status=12` (`Unable to join Game 211`). The derivation below remains
the fallback for a reply without an fqdn:

```
<NetStackTokenValue first 16 bytes as hex>-<MachineAddress hex>-<NetStackPort %04x>.<udmux last octet + 1>.qdmux.roblox.com
```

The UDMUX edge must have an **odd** last octet and must not be `255`. An even
edge cannot be patched; the host retries with fresh UUIDs (four attempts).

## What the loader URL path returns now

The response's `joinScriptUrl` is
`https://assetgame.roblox.com/Game/Join.ashx?ticketVersion=2&ticket=…`.
Measured 2026-12-02: **HTTP 301**, then
`https://www.roblox.com/request-error?code=404` — the legacy endpoint no longer
serves this join. The response has **no `authenticationUrl`**, so there is no
loader URL left to fetch. The host must do the join itself.

## What was tried

| `JoinScript` value | Result |
| --- | --- |
| the whole `gamejoin` response (joinScript + joinTicket + …) | ignored; `[asm] loading status … "Waiting for an available server"` |
| the `joinScript` object only, with `gameFqdn` | `join: initialized dm`; no "Waiting"; `No DM yet`; black |
| `joinScript` + `JoinTicket` + `JobId` + empty `AuthenticationTicket` | `join: initialized dm`; no "Waiting"; 14,294 draws / 7,302 clears / 3,274 turns in 60 s; **still black** |
| 0.749: the same keys plus `joinScriptUrl`, `set_authenticated_user_id(UserId)` | `join: initialized dm`; `No DM yet` once, then `Bind workspace`; 191 draws / 124 clears / 118 turns in 60 s; no `[wt]` connect; **still black** |

The whole-response rejection is the measured contract: `JoinScript` is the
`joinScript` object, not the wrapper.

## Current result and the blocker

With the host pre-join:

```
[http] gamejoin status=2 http=200 joinScript=4629 jobId=1 joinTicket=0 fqdn=…
[prep] gamejoin injected: JoinScript=4629 B JobId=… JoinTicket=0 B
[prep] place=1818 settings_bytes=1492432 bindings=31 failures=0
```

`joinTicket=0` in these earlier lines is the host's parse failure, not an empty
reply: the value is an object (see the 2026-12-02 bullet below). After the fix
the same lines read `joinTicket=7,698` B and `bindings=35`.

```
… UgcExperienceController: join: initialized dm 0x…
… SurfaceController [_:1]::replaceDataModel: (stage:0, window = 0x0)
… SurfaceController::RenderJob::stepDataModelJob: No DM yet. Continue...
```

- **The join is accepted**: `join: initialized dm`, stage `UGCGame`. With
  the 0 B `joinTicket` reply the engine then logs
  `[asm] loading status source=0 msg="Waiting for an available server"
  err=-1 status=-1`; the 2 B-ticket manual run did not print that status.
- **The surface is created, but the data model is not attached to it**: the
  next lines after `window = 0x0` are `RenderView created[1]` and
  `SurfaceController::start dataModel(0x…)`, so the null window does not stop
  the render view. The render job then still reports `No DM yet`.
- **The null window is not host-specific.** The same wasm contains the string
  `updateWindowHandle(%p) unimplemented`; the browser build has no native
  window handle either. `window = 0x0` alone is therefore not evidence of a
  missing host call.
- **No WebTransport connect**: `[wt]` prints only the startup
  `ngtcp2/nghttp3 RNA layer ready (ALPN h3)`; `rbx_wasm_rna_connect_js` is never
  called. The CONNECT path is now draft-02-correct (`:protocol` plus the offer
  header, response draft logged), but it cannot run until the engine calls
  connect — and nghttp3 still cannot emit `SETTINGS_ENABLE_WEBTRANSPORT`.
- **The GL path is live**: 315–14,294 draws and 192–7,302 clears per run,
  `last_fbo=0`, `draw_fbo=0`, viewport `0,0,1366,699` (or `0,0,1280,699`).
  The 14,294-draw run had `frame_us=18,328`; the 315-draw run had
  `frame_us=410,079`, i.e. the engine was stalled waiting for the server.
- **The screenshot is black** in every run: 5,029 B for the pre-join run and
  5,225 B for the 14,294-draw manual run, both showing only the `Weblox` title
  bar.

This is not an import/stub failure. All 31 embind bindings load with 0
failures, `tools/gen_stubs.py` generates 0 stubs for this header, the GL
surface has 0 missing entry points, and all 55 asm-const keys have a host
case. The missing piece is the handoff from the started data model to the
render job, plus the server connect — not another `w2c_env_*` implementation.

### 0.749 O0 run (2026-12-02)

Measured against `version-aef21dbbee1e453e`, Linux x64, 0.749 O0 archive
`914990cc…`, place 1818, live settings; 40 s and 60 s runs. The handoff now gets
further than the 1ef runs above:

```
[http] gamejoin status=2 http=200 joinScript=4639 jobId=1 joinTicket=0 joinScriptUrl=1490 fqdn=…
[prep] gamejoin injected: JoinScript=4639 B JobId=… JoinTicket=0 B JoinScriptUrl=1490 B
… UgcExperienceController: join: initialized dm 0x…
… SurfaceController [_:1]::replaceDataModel: (stage:0, window = 0x0)
… SurfaceController[_:1]::start dataModel(0x…)
… SurfaceController::RenderJob::stepDataModelJob: No DM yet. Continue...
… SurfaceController::RenderJob::scheduleRender: No data model. Bind workspace now...
```

- `No DM yet` and `Bind workspace now` are each logged **once**, not every
  frame. The 60 s run then records `RUN_TURNS=118`, `draws=191`, `clears=124`,
  so the render job is running; the frame is still black.
- `set_authenticated_user_id(UserId)` returns `ok` but does not start the
  transport.
- The 0.749 settings blob was captured on 2026-12-02 from
  `GET https://clientsettingscdn.roblox.com/v2/settings/application/WebClientApp`
  (**HTTP 200, 1,440,303 B**, 24,931 keys; v1 returns 404). It has 72 keys the
  1ef blob lacks, and the real values `FIntWasmMemoryPages=32767`,
  `FFlagWasmPreferWebGPU=True`. With those two overridden by the page values
  (`32768`, `False`) the run behaves the same: `[prep] settings_bytes=1472544`,
  transport initialized, no connect.
- The engine **never requests** the injected `joinScriptUrl`: the only `[http]`
  line is the host's `gamejoin` POST. Its own launch path is therefore not
  consuming this settings key.
- **`JoinTicket` was empty until 2026-12-02.** The live reply's top-level
  `joinTicket` is an object, not a string; `src/http.c` read it with
  `yyjson_get_str` (NULL) and the host injected `""`. It now serialises the
  object (7,702 B injected) and `inject_join`'s capacity bug, which aborted
  every run at the second `APPEND` once the ticket grew, is fixed. Result:
  `bindings=35`, `failures=0`, still no `rbx_wasm_rna_connect_js`.
- One deferred task still traps with `Unaligned atomic memory access` once per
  run (usually 1–3 s after `submitStartGameTask`), then the loop continues for
  thousands of turns. It is not fatal but is unexplained; see the open
  questions.
- A synthetic `browserTrackerId` does **not** fill the SignalR `?id=`: the URL
  stays `wss://realtime-signalr.roblox.com/userhub/?id=` and still times out.
  The page's real `RBXTracker` cookie was not available, so the id source is
  unknown.
- `rbx_wasm_rna_connect_js` is still never called. `[wt]` prints only
  `ngtcp2/nghttp3 RNA layer ready (ALPN h3)`.
- The engine opens `wss://realtime-signalr.roblox.com/userhub/?id=` with an
  empty id, three times in 60 s. The host WebSocket layer logs `[ws] error 22`
  (curl HTTP error) and the engine logs `SignalRCoreError ... Handshake timed
  out`. No `negotiate` request is made. The same empty-id attempt happens with
  and without `set_launch_params`; passing the join payload to
  `set_launch_params` is wrong and was removed.

## How the pre-join is wired

- `src/http.c:weblox_http_prefetch_join()` — POST, `gameFqdn` patch, parse
  `status`/`joinScript`/`joinTicket`/`jobId`, retry on an unusable UDMUX edge.
- `src/prepare.c:inject_join()` — adds the four loader keys to the settings at
  the root and inside `applicationSettings`, before
  `set_preloaded_flags`.
- `src/prepare.c:weblox_prepare()` — calls the prefetch once, logs
  `[http] gamejoin …` and `[prep] gamejoin injected …`; without a cookie it
  skips and the engine falls back to `Waiting for an available server`.

To reproduce:

```sh
cmake --build build-static --target weblox -j 8
WC_SETTINGS=/tmp/wc-settings-1ef.json \
WC_COOKIE_FILE="$HOME/mizg.txt" \
WC_PLACE=1818 WEBLOX_RUN_MS=60000 ./build-static/weblox
```

`/tmp/wc-settings-1ef.json` is the live `WebClientApp` response with
`FFlagWasmPreferWebGPU=False` and `FIntWasmMemoryPages=32768`; it is not
committed. The cookie file is not committed either.

## Open questions

1. Why does the render job still report `No DM yet` after
   `replaceDataModel` and `start dataModel(0x…)` on the same DM? Both the DM
   and the render view now exist, so the open question is the handoff between
   them, not the null window.
2. ~~The page-only `asm_const` keys may create a `WebView`/window.~~ **Closed
   2026-12-02** by reading the `1ef` closures in `WebClient.js`. The no-op
   keys are `9099953` (tab-blocked prompt), `9102932`/`9103046`/`9103637`/
   `9104828`/`9106623`/`9107053` (`rbx-webview-container` tab/iframe UI),
   `9118661`/`9118718`/`9118945` (`preinitializedWebGPUDevice` probes),
   `9119019` (`saveIxpSettings`) and `9119194` (MicroProfiler download). None
   creates an engine window; the page passes the DOM `<canvas>` to the module
   and has no window-handle API. The key count also matches exactly: 55 keys
   in `WebClient.js`, 55 `case` labels in `src/asm_const.c`.
3. ~~The latest replies have a 0 B `joinTicket`.~~ **Closed 2026-12-02:** the
   reply carries a 7.7 KB object; the host read it with `yyjson_get_str` and
   injected an empty string. The ticket is now injected and the result is
   unchanged (no connect), so the ticket alone is not the difference.
4. Why does the 0.749 engine open SignalR `/userhub/?id=` with an empty id and
   never send a `negotiate` request? The host WebSocket layer sees the empty-id
   URL and curl returns error 22.
5. Why is an injected `joinScriptUrl` not fetched by the 0.749 engine, even
   though the page's `GameLaunch` path is documented to consume it? The engine
   makes no `[http]` request after the host's `gamejoin` POST.
