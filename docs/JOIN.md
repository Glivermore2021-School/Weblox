# Game join: the loader contract, the host pre-join, and the replication stream

Measured 2026-12-02 against `version-1ef59424f70d4932`, Linux x64, Mesa Intel
UHD 620, live `WebClientApp` settings. Nothing in this file is inferred from a
previous client build.

The final section is a separate 0.749 O0 measurement against
`version-aef21dbbee1e453e` on the same machine. It supersedes the 1ef result
only where it says so.

**Update 2026-12-05:** the 0.749 host now joins and renders place 1818 on
WebGPU; the window shows the Crossroads scene and its UI
([docs/RENDERING.md](RENDERING.md#webgpu-renders-a-visible-frame-2026-12-05)).
The replication stream's last failure was host-side: a fixed 64-slot
cross-thread signal queue dropped a chunk, the engine's zstd decoder saw a
corrupt packet and the client disconnected. The queue now grows and drains
fully; the engine ring is byte-identical to the received QUIC stream. The
sections below that say “still black” are the earlier 1ef/0.749 measurements,
kept as history.

**Update 2026-12-06:** the client reaches `selectedTransport=RbxTransport`,
`CONNECT status=200`, `Replicator created` and a peer id only with the full
live settings blob (`WC_SETTINGS`, **1,450,045 B**). A 243-byte minimal blob
with `FFlagUseRbxTransportClient3=True` still logged
`useRbxTransportEnabled=false` and `no available transport`; why the small
blob is insufficient is unknown. The same run also needs
`FFlagWasmPreferWebGPU=True` to show the world; see
[`RENDERING.md`](RENDERING.md).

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
`SETTINGS_ENABLE_WEBTRANSPORT` through nghttp3. The host now takes the
hand-rolled route: it owns the client control stream (unbound from nghttp3) and
writes the draft-02 SETTINGS frame itself; nghttp3 binds only QPACK.

## The request the server receives, and its silence (2026-12-04)

Measured on `build-749`, place 1818, `WC_PREJOIN=1 WC_WT_CONNECT=1`, against
the direct allocation `ec2-35-174-5-189.compute-1.amazonaws.com:62090`:

| Step | Measured |
| --- | --- |
| ClientHello | 294 B in one packet with `SSL_set1_groups_list("X25519:P-256:P-384")`; a 1,524 B hello (X25519MLKEM768) got the Retry and nothing else |
| Handshake | ServerHello, 631 B Handshake flight, client Finished → `[wt] handshake completed`, then a 1,200 B server Initial |
| Control stream | stream type `0x00`, SETTINGS frame length 28: `0x08=1`, `0x33=1`, `0xffd277=1`, `0xc671706a=1`, `0x2b603743=1`, `0x2b603742=1` — the list the Deno host sent, and that joined |
| Request | `CONNECT`, `:scheme https`, `:authority <host>:<port>`, `:path /wt?X-Rbx-Capabilities=<caps>&X-Rbx-Close-Reason=utf8-v1`, `:protocol webtransport`, `sec-webtransport-http3-draft02: 1`, `origin`, `user-agent` — on stream 0 |
| Reply | one 596 B 1-RTT packet (5 B ACK + 562 B of 1-RTT CRYPTO, a `NewSessionTicket`), then only 42–46 B packets; no `:status`, no `sec-webtransport-http3-draft` response header |

The caps token is per join: `joinScript.NetStackConfig` is URL-encoded JSON —
`{"pubKey":"…","port":62090,"caps":"1a2ddbc750f3189e","certHashes":["…"]}` —
so another session's token (`102dcbc750b3189e`) is not this one. The host reads
`caps`, `port` and `certHashes` from it in `read_netstack_config`.

A deliberately wrong path does not come back 400 on this allocation:
`/wt?cap=<caps>` returned no reply at all, so the CONNECT does not reach qdmux.
That contradicts the 2026-12-02 probe's 400 for the same wrong path; the two
measurements are kept side by side, and what changed is unknown. The
`sec-webtransport-http3-draft02` value, the path spelling with `%2D`, the
`origin` (`https://www.roblox.com` and the endpoint itself) and no `origin`/UA
were each measured with no reply.

`DirectServerReturn=true`, `UdmuxEndpoints=[]` and `NetStackTokenValue` all
zeros in this reply, so the derived `…qdmux.roblox.com` host cannot be built
for it; the raw `gameFqdn` (the ec2 host) is the only endpoint.

`WC_WT_PCAP` and `WC_WT_KEYLOG` capture every datagram and the TLS secrets;
`WC_WT_CAPS`, `WC_WT_ORIGIN`, `WC_WT_UA`, `WC_WT_PATH` and `WC_WT_ENC` change
the request shape for A/B probes.

## Chrome fails on the same endpoint (2026-12-04)

`dumpcap -i any -P -f udp -w /tmp/chrome-join.pcap` with
`tools/cdp_join.py --place-id 1818` driving Chrome 158.0.8127.88 recorded
`joinGameSucceeded`, then
`Network.webTransportCreated https://ec2-…:62090/wt?X%2DRbx%2DCapabilities=102dcbc750b3189e`,
then `WebTransportError: Opening handshake failed` and the page's error 279.

The 5-tuple has 15 packets: a 1,250 B client Initial (SCID length 0, DCID
`0124dff9627ab55f`), **two 105 B Retries** from the server, the retried
Initial with the token, then a **57 B server Initial that carries only
`ACK(largest=3)` — no CRYPTO and no ServerHello**, seven 1,250 B
retransmissions, and the client's `CONNECTION_CLOSE`:

```
25: No recent network activity after 4000522us. Timeout:4s num_undecryptable_packets: 0 {}
```

Chrome therefore times out after 4 s without a ServerHello. The host's own
client reaches a ServerHello and a 631 B Handshake flight, so it is *ahead* of
Chrome on this endpoint; both stop at the same place — the endpoint answers
nothing after the Retry/ACK. Admission cannot be measured until the endpoint
answers Chrome again.

Note on the token: Chrome's URL carries `X%2DRbx%2DCapabilities=102dcbc750b3189e`
on this join while the gamejoin reply's `NetStackConfig.caps` is
`1a2ddbc750f3189e` — the two differ, so `caps` is not the URL token; which
field the engine uses for the URL token is unknown.

`SSLKEYLOGFILE` held 50 TLS-over-TCP sessions and no QUIC secrets.

## What the engine does not do

The `1ef` engine does **not** call `gamejoin`. The host injects the join keys
into the settings blob (`set_preloaded_flags`), which is measured accepted
(`bindings=35 failures=0`), and the `0.749` engine does not read them either
(see [the matched 0.749 host](#the-matched-0749-host-2026-12-02)):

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
`WC_PREJOIN=off` skips the handoff and leaves any join to the engine.

`set_launch_params` is **not** part of a normal join: the 0.749
`WasmPlayer.js` calls it only when the URL carries a deep-link query
(`Ce`: `userId`, `launchData`, `gameInstanceId`, `accessCode`, `linkCode`,
`placeId`; values are strings). Measured 2026-12-02 on 0.749, a JSON object
with `joinScriptUrl`/`joinScript` and
`https://www.roblox.com/games/start?placeId=1818` each logged
`[LIFECYCLE] ignoring invalid deep link launch params`, while the loader's own
shape `{"userId":"2477467842","placeId":"1818"}` is accepted without that
error and still makes no `gamejoin` request (`WC_DEEPLINK`). So it is not the
gamejoin handoff.

**`__wasmDevSettings` is the loader's auth object, not the join payload.** In
the 0.749 `WasmPlayer.js` (38,371 B) the only read is
`b = window.__wasmDevSettings`, and the fields it uses are `authCookie`,
`isCookieFromPool`, `allocateCookieFromPool`, `setAuthCookie`, `baseUrl`,
`apiProxy` and `getFlagOverrides`. The file contains no `JoinScript`,
`JoinTicket`, `gamejoin` or `launchUGCGame` string at all. That corrects the
table above: the four keys describe what the host injects and what the engine
accepts, not a documented `GameLaunch` handoff into `__wasmDevSettings`.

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

The “still black” rows were measured before the WebGPU join and the three
2026-12-05 render/stack/queue fixes; see the update at the top.

The whole-response rejection is the measured contract: `JoinScript` is the
`joinScript` object, not the wrapper.

## Current result and the blocker (measured 2026-12-02/03; closed 2026-12-05)

This section records the GL/1ef-era result. The 0.749 WebGPU join now renders
a visible frame, and `rbx_wasm_rna_connect_js` is called (see the 2026-12-05
sections and `docs/RENDERING.md`). The measurements below are kept as history.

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
surface has 0 missing entry points, and all 55 `1ef` asm-const keys (plus the
59 `aef` keys below) have a host case. The missing piece is the handoff from
the started data model to the render job, plus the server connect — not another
`w2c_env_*` implementation.

The same `aef` engine in a browser now joins: an MV3 content script (removed
on 2026-12-03) answered the gate and `play.roblox.com` joined the experience
with no engine change at all. That join ran the build this
pin names: 62 of the recorded `setup.rbxcdn.com` URLs in the run name
`version-aef21dbbee1e453e`, and the page loaded `WebClient.js` from that base
(171,077 B, `c09b2ddb…`). The JS read as the oracle is `.cache/js-749/`
(`WasmPlayer.js` 43,618 B, `9bb9474d…`), the same generation; `.cache/js/` is
an older pair (165,774 B / 38,371 B) of unknown client version. So the account, the place, the endpoint
and this engine build are all joinable, and the remaining gap is **on the host
side** — the loader/host inputs or the engine call that starts its own join — not
the server's answer. That join calls `rbx_wasm_rna_connect_js` **0 times** and
runs neither WebTransport probe, so the import this host treats as the join
starter is not what a real client uses (measured 2026-12-03, see
[`IMPORTS.md`](IMPORTS.md#a-joined-browser-client-135-of-330-imports-no-connect_js)).

Matching the browser's loader inputs is not enough by itself: with
`WC_PREJOIN=off WC_LAUNCH_PARAMS=off` on `build-749` (150 turns, place 189707)
the host passes `set_place_id` with no launch JSON, like the page, and still does
not join: one `[ws] open`, `join: initialized dm` only at the end, `draws=0`,
`viewport=0,0,0,0`, and no `gamejoin` request. So the next evidence has to come
from the working browser's own post-boot traffic, not from the loader inputs.

### 0.749 aef run (2026-12-03)

Measured against the live **`version-aef21dbbee1e453e`** engine, 0.749 O0
archive, place 1818, live settings. `src/asm_const.c` was still carrying the
**1ef** `Gr` table (55 keys, 9,098,847–9,120,436); every aef key fell through
to `unknown()`:

- `performance.now()` is **9,166,919** (the 1ef performance key is 9,099,687),
  so it returned 0 on every call.
- the loading-status hook is **9,166,367** (`__onEngineLoadingStatus`); the 1ef
  loading key is 9,099,118.

The aef table has **59 keys, 9,165,958–9,187,167**, extracted from the working
Deno mirror's `WebClient.js` (171,077 B; the `.cache/js` page is 165,774 B).
`src/asm_const.c` now implements both tables. After the fix the engine starts,
runs the game Lua, and logs

```
[LIFECYCLE] ugcGameLuaWillStart
UgcExperienceController: submitStartGameTask: scrips are loaded 0x…
[asm] loading status source=gui-service msg="Waiting for an available server" err=-1 status=-1
```

but still no `[LIFECYCLE] joinGameSucceeded`, no `NetworkClient:Create` and no
`[draft02]`. The host pre-join is `status=2` with a **UUID `jobId`** and a real
`gameFqdn`; `WC_JOIN_PATH=/v1/join-game-instance` answers with no usable
`gameFqdn` (it needs an instance id). The Deno host is in game with the same
engine and the same pins: it posts the join with `rbx-user-agent:
Roblox/Darwin` (Chrome UA) and lets `patchJoin` derive the browser VIP route
(`UdmuxEndpoints[0].Address`, last octet +1). The host still sends
`Roblox/Web`, which gets the server-allocated native fqdn instead.

### 0.749 O0 run (2026-12-02)

Measured against `version-aef21dbbee1e453e`, Linux x64, then-pinned 0.749 O0
archive `914990cc…`, place 1818, live settings; 40 s and 60 s runs. The handoff now gets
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
  transport initialized, no connect. A 2026-12-03 run with
  `FFlagWasmPreferWebGPU=True` and `FIntWasmMemoryPages=32768`
  (`/tmp/wc-settings-webgpu.json`) behaves the same: one `[http]` line (auth),
  48 `[fetch]`, no `[wt] connect`, and `Waiting for an available server`.
- The engine **never requests** the injected `joinScriptUrl`: the only `[http]`
  line is the host's `gamejoin` POST. Its own launch path is therefore not
  consuming this settings key.
- **`JoinTicket` was empty until 2026-12-02.** The live reply's top-level
  `joinTicket` is an object, not a string; `src/http.c` read it with
  `yyjson_get_str` (NULL) and the host injected `""`. It now serialises the
  object (7,702 B injected) and `inject_join`'s capacity bug, which aborted
  every run at the second `APPEND` once the ticket grew, is fixed. Result:
  `bindings=35`, `failures=0`, still no `rbx_wasm_rna_connect_js`.
- One task still traps with `Unaligned atomic memory access` once per run
  (1–3 s after `submitStartGameTask`). It was read as non-fatal because an
  earlier run kept turning after it; the 2026-12-03 1,500-turn run shows the
  trap in the turn root and no engine turn after it (see
  [below](#the-turn-root-dies-on-an-unaligned-atomic-2026-12-03)). It is now
  logged and ignored; the trigger is still unexplained.
- A synthetic `browserTrackerId` does **not** fill the SignalR `?id=`: the URL
  stays `wss://realtime-signalr.roblox.com/userhub/?id=` and still times out.
  The page's real `RBXTracker` cookie was not available, so the id source is
  unknown.
- `rbx_wasm_rna_connect_js` is still never called. `[wt]` prints only
  `ngtcp2/nghttp3 RNA layer ready (ALPN h3)`.
- The engine opens `wss://realtime-signalr.roblox.com/userhub/?id=` with an
  empty id, three times in 60 s. The host WebSocket layer logs `[ws] error 22`
  (curl HTTP error; the upgrade lacked the cookie, fixed 2026-12-03 — see
  [below](#the-signalr-upgrade-needs-the-cookie-and-the-engine-still-sends-nothing-2026-12-03))
  and the engine logs `SignalRCoreError ... Handshake timed
  out`. No `negotiate` request is made. The same empty-id attempt happens with
  and without `set_launch_params`; passing the join payload to
  `set_launch_params` is wrong and was removed.

## The matched 0.749 host (2026-12-02)

A fresh `build-749` (`cmake -S . -B build-749 -DWEBLOX_ENGINE_OPT=O0`) pairs
the then-pinned 0.749 O0 archive (`914990cc…`) with the `aef` asset base and the
`data/meta.json` built from the `aef` fsindex. It boots:

```
[http] gamejoin status=2 http=200 joinScript=4645 jobId=… joinTicket=7710 joinScriptUrl=1488 fqdn=…
[prep] place=1818 settings_bytes=1472504 bindings=35 failures=0
… [FLog::DataModelPatchConfigurer] deserializeAndVerifyPatch with blake3
… [FLog::Output] Hello world, CLI-208683!        (the InExperience patch Lua)
… [FLog::UgcExperienceController] join: initialized dm 0x…
[LIFECYCLE] ugcGameLuaWillStart
… SurfaceController::start dataModel(0x…), setStage: (stage:UGCGame)
… SurfaceController::RenderJob::stepDataModelJob: No DM yet. Continue...
… SurfaceController::RenderJob::scheduleRender: No data model. Bind workspace now...
… [FLog::Graphics] Loaded 1827 shaders from pack glsles3_web variant default (5171229 bytes)
… [FLog::Graphics] Compiled 786 shaders in 420 ms
… [FLog::Graphics] SceneManager: resizing main targets to 1366x699
[gl] draws=3 clears=7 last_fbo=0 draw_fbo=0 viewport=0,0,1366,699
```

The renderer comes up (GL ES 3.2, `SceneManager` sized, 786 shaders compiled)
and the 200-turn run reports `RUN_TURNS=200`; the window is still black, for
two separate measured reasons.

1. **No game join is attempted.** `rbx_wasm_rna_connect_js` is never called and
   `rbx_wasm_rna_is_supported_js` is never called either; `[wt]` prints only
   the startup ALPN line. The engine has `GameJoinV2::finishJoinGamePostV2` and
   `WebPlayGameLaunch joinScriptUrl is empty`, but neither path ran, and the run
   makes **no** HTTP request for the join (the only `[http]` lines are the
   host's). `WC_PREJOIN=off` proves the injection is not the trigger: it logs
   the same `join: initialized dm` and zero `[http]` requests. The loader's own
   deep-link payload (`WC_DEEPLINK`: `{"userId":"…","placeId":"1818"}`, both
   strings) is accepted by `set_launch_params` without the invalid-deep-link
   error and still makes no `gamejoin` request. `launchUGCGame` is not a wasm
   export and not one of the 35 embind bindings.
2. **Four material shaders are missing from the pack.**
   `DefaultUnifiedPlasticVS81100001`, `DefaultUnifiedPlasticVS40100001`,
   `DefaultUnifiedPlasticVS81100007` and `DefaultUnifiedPlasticVS40100007` each
   log `Error: shader … is not available` after `Bind workspace now`.

`No DM yet` and `Bind workspace now` are each logged once; they are the render
job noticing that the DataModel it was started with is the loading-screen app,
not a loaded place. Nothing in this run is an import or stub failure: every one
of the 343 imports is implemented, `bindings=35 failures=0`, and the only
trapped path is `[fib] wasm trap Call stack exhausted (10)` at shutdown.

### The oracle's join is page XHR; the host already derives its fqdn (2026-12-03)

`build/deno-old/page/xhr.ts` is the join path that joined in the Deno client.
It POSTs to `gamejoin.roblox.com/v1/join-game*` with
`rbx-user-agent: Roblox/Darwin`, retries up to 30 times while the reply's
`NetStackTokenValue` is shorter than 16 characters, and, when the reply has no
`gameFqdn`, derives `<token>-<machine>-<port>.<browser VIP>.qdmux.roblox.com`
from `UdmuxEndpoints`/`MachineAddress`/`NetStackPort`. `page/env.ts` selects
`Roblox/WinInet` only with `WC_RAKNET=1`. The host's `src/http.c` already
derives the same route (measured `…-0a1e06a5-dace.80740d23.qdmux.roblox.com`),
so fqdn derivation is not the missing piece: the engine never issues the join
POST (the host's pre-join only injects the reply into settings), and
`rbx_wasm_rna_connect_js` is never called. `WasmLoader.js` is only engine
resolution (channel/version, `WasmPlayer.js` injection); it has no join code.
Porting the page's GameLaunch join into the host is the next step.

### The SignalR upgrade needs the cookie, and the engine still sends nothing (2026-12-03)

`src/websocket.c` used to open `wss://realtime-signalr.roblox.com/userhub/?id=`
without the page's credentials, so every attempt logged `[ws] error 22` (curl
`CURLE_HTTP_RETURNED_ERROR`, an HTTP error status in reply to the upgrade). A
browser supplies the cookie jar and an `Origin` on the upgrade; the host now
adds `Cookie`, `Origin: https://play.roblox.com` and a `Referer` for Roblox
hosts. Measured on `build-749` (0.749 O0, place 1818, `WC_PREJOIN=1`, 200
turns): the socket logs `[ws] open …` twice, the engine's own asset fetches run
(`[fetch] js_fetch_file …/content/…`, 43 calls) and the run reports `draws=21`.
Nothing else changed measurably: the engine sends **no** frame (`[ws] send` and
`[ws] send-binary` never print), receives **no** frame (`[ws] message` never
prints), `rbx_wasm_rna_is_supported_js` and `rbx_wasm_rna_connect_js` are still
never called, `[wt]` still prints only `ngtcp2/nghttp3 RNA layer ready (ALPN
h3)`, and the loading status is still `Waiting for an available server`. The
`?id=` stays empty, so the socket can be open without a session the server
routes to (a synthetic `browserTrackerId` does not fill it; see the 0.749 O0
section above).

### The Deno host did not join on 2026-12-03 either

Measured with `build/deno-old` (its mirror is the same `aef` engine the host
pins) on place 189707. It boots, posts its own requests (`[xhr] POST
https://assetdelivery.roblox.com/v3/assets/prewarm -> 401`, `[xhr] GET
https://apis.roblox.com/realtime-replay-api/v1/config -> 401`, `[xhr] GET
https://gameinternationalization.roblox.com/… -> 403`) and ends at
`[LIFECYCLE] joinGameFailed state=12`, the client's "you do not have permission
to join the experience". No `gamejoin` POST appears in its XHR log in either
mode: its default `rbx-user-agent: Roblox/Darwin` and `WC_WEB_JOIN_UA=1`
(`Roblox/Web`, the host's identity) both end at that state. Neither run reaches
WebTransport: `draft02` appears **0** times in both logs, so there is no
`[draft02] CONNECT`, no `INCOMING STREAM ACCEPTED`, no `Connection accepted`,
no `Time taken to initialize schema` and no `Assigned peer id`. Deno 2.9.8 also logs
`[wasm-cors] engine sent non-allowlisted request header: Roblox-Usage-Context`
and `… rbx-public-caller-application-name`, so Deno's wasm network sandbox drops
headers the engine sends. The Deno host is therefore not a live oracle for a
successful join right now, and Deno is not a usable oracle for this gate.

Measured by hand with the same cookie (`curl`, `rbx-user-agent: Roblox/Web`):
`users.roblox.com/v1/users/authenticated` is HTTP 200 (61 B, id 2477467842),
and `gamejoin.roblox.com/v1/join-game` is HTTP 200 for place 1818 (14,060 B)
and 189707 (14,168 B), both `status=2` with a real `…qdmux.roblox.com`
`gameFqdn` and a `NetStackTokenValue`. The identity and the endpoint are live;
state 12 comes from the engine's own request path, not from the account or the
place.

### The web play page redirects itself before the client boots (2026-12-03)

Measured with `curl` and by reading the page's own chunk on 2026-12-03, not from
memory:

- `GET https://play.roblox.com/games/start?placeId=1818` is **HTTP 200,
  4,623 B** — a Next.js shell with the loading overlay. It is still served.
- `GET https://play.roblox.com/` is **302 → `https://www.roblox.com/`**
  (CloudFront), and `GET https://play.roblox.com/games/1818` is **404, 2,831 B**;
  only the `/games/start?placeId=…` path exists.
- `/_next/static/chunks/955-af66d1a93044c2b1.js` is **HTTP 200, 116,082 B**.
  It fetches `https://apis.roblox.com/guac-v2/v1/playtest-access/<placeId>`
  (`credentials: "include"`), and when `hasAccess !== true` it calls
  `window.location.replace("https://www.roblox.com/games/start?<query>&wasmRedirect=1")`
  and returns. The engine is never started on that branch; on the success branch
  the page logs `WasmPlay_PlaytesterBypass` and only then appends
  `WasmLoader.js`.

So the bounce away from `play.roblox.com` is **client-side, one `fetch` deep,
before the client boots**. Blocking the `www.roblox.com` navigation alone would
not help: the page `return`s after the redirect call. `tools/cdp_join.py`
answers that one request with `Fetch.fulfillRequest`; the MV3 content script
gave the same answer until it was removed on 2026-12-03, and it was restored
outside the repo on 2026-12-04 (`/home/john/keep-play-extension`, the commit
`838324f` tree) and joins again (below). The access answer is the only gate
between the browser client and a join, and it is the page's gate only — `src/`
never fetches `guac-v2/v1/playtest-access` (measured 2026-12-03: `grep -rn`
over `src/` for `guac`, `playtest-access` and `hasAccess` returns nothing),
so the harness's answer is oracle scaffolding, never a host dependency.
Measured after the relaunch: none of `/tmp/cdp-profile`,
`/tmp/cdp-profile-verify` or `/tmp/weblox-cdp-profile` records an unpacked
extension (`"location":4` count 0 in every `Preferences`) and
`Extensions.loadUnpacked` is refused on a page session, so those joins were
answered by the harness's `Fetch.fulfillRequest`. The host's engine join path
still never runs, so the remaining gap is on the host side, not in the account
or the endpoint.

A hand-driven Chrome needs nothing installed either: `--attach` answers the
gate on the attached page session with `Fetch.fulfillRequest`. Measured
2026-12-03 on
`/tmp/weblox-cdp-profile`, whose `Default/Preferences` `extensions.settings`
locations are `[5,5,6,5,5,10]` (no `4` unpacked): `[cdp] answering gate:
.../playtest-access/1818`, then `200 GET` on that URL among 54 recorded
requests, the same `version-aef21dbbee1e453e` base (`WebClient.wasm.br`,
`Content-Length: 23,893,138`), no navigation away from
`play.roblox.com/games/start?placeId=1818`, and title "Crossroads". Read from
the live page after the run: 660 import keys / 270 called (135 names, each
counted under `env` and `wasi_snapshot_preview1`), 85 of 86 exports, two
SignalR sockets, no `WebTransport` in the page realm. That run's socket
dropped with `1011 keepalive ping timeout` at the end, so the harness writes
`--rbxlog` on every progress tick and connects with `ping_interval=None`; the
page kept running and gave the record above. That log's 54 requests contain
no `gamejoin`, because the join is a worker's request and the worker targets
got only `Runtime.enable` on that run; with no extension loaded, nothing
answers the gate when no CDP client is attached.

## The restored extension still joins (2026-12-04)

Added 2026-12-04. `.ROBLOSECURITY` was set with `Network.setCookie` (value
1,136 B, `{"success":true}`), the observer enabled `Page`, `Runtime` and
`Network` but **not** `Fetch`, and the extension loaded unpacked from
`/home/john/keep-play-extension`. The page joined place 1818 twice: once in a
fresh profile and once after a browser restart.

| Evidence | Measurement |
| --- | --- |
| gate | console `[keep-play] answered …/guac-v2/v1/playtest-access/1818 hasAccess=true` at 0.1–0.8 s |
| gate on the network | **0** of 100–101 page requests name `playtest-access` |
| frame | never leaves `https://play.roblox.com/games/start?placeId=1818`; title `Crossroads` |
| engine | `version-aef21dbbee1e453e`: `WasmPlayer.js`, `WebClient.wasm.br`, `[WasmPlayer] Selected WebGPU`, `[WasmPlayer] Engine channel set to "production"` |
| adapter | `texture-compression-bc`, `-etc2`, `-astc`, `texture-formats-tier1`, `rg11b10ufloat-renderable`, `float32-filterable`, `timestamp-query` all true |
| render | `SceneManager: resizing main targets to 1366x593`; `[MAIN] heartbeat` every 500 ms |
| join | screenshot: spawn plate, avatar, backpack bar, health bar, leaderboard with the account (`MissGurl_2343`) and other players |

The page's 101 requests contain no `gamejoin`, because the join is a worker's
POST (the section below); this run attached no worker target, so it proves the
browser join, not the wire detail.

Reload caveat: reloading while the first engine was joined failed at 1.7 s
with `[WasmPlayer] startup failed: RangeError: WebAssembly.Memory(): could
not allocate memory` (`free` 764 MiB available of 7.6 GiB); after Chrome was
restarted (2.1 GiB available) the same profile joined again. That is browser
memory pressure, not a transport result.

That measurement contradicts the "never answers" section below for the
browser: that section is the host's 1,200 B Initial with no extension
involved. Which client, if any, the endpoint refuses today is unmeasured.

## The join is a worker's POST, then WebTransport (2026-12-03)

Added 2026-12-03. Traced with `tools/cdp_join.py --attach` once the harness
enabled Network on every attached target; before that the page session logged
54 requests and none was the join. The run recorded **529** requests, **370**
from `em-pthread` worker targets and **159** from the page:

| Request | Session | Status | Bytes |
| --- | --- | --- | --- |
| `POST https://gamejoin.roblox.com/v1/join-game` | worker `D9DAD65A…` | 200 | 9,914 |
| `OPTIONS https://gamejoin.roblox.com/v1/join-game` | page | 200 | 0 |
| `POST https://apis.roblox.com/realtime-replay-api/v1/replay` | worker | 403, then 200 | — |

`Network.webTransportCreated` followed in worker session `4E122F36…` for
`https://653693a244848573c6432c8dde32e7ff-0a220283-c576.80741f22.qdmux.roblox.com:50550/wt?X%2DRbx%2DCapabilities=102dcbc750b3189e&X-Rbx-Close-Reason=utf8-v1`,
with `webTransportConnectionEstablished` on that same session. The engine
logged `Transport selection: … selectedTransport=RbxTransport, rccPort=50550,
DatacenterId=25960`, `UDMUX Address = 128.116.31.34, Port = 50550`,
`Connection accepted from 128.116.31.34|50550`, `Replicator created for
player 1.0.0.0|38418` and `Assigned peer id = 798`.

So the join is the engine's own request, issued from an `em-pthread` worker
realm, and so is WebTransport; the page only sends the CORS preflight and
keeps its SignalR `userhub` socket. `src/http.c` already builds that exact
`qdmux` name (`token-hex - rcc-ip-hex - netstack-port-hex . (udmux last octet
+ 1) . qdmux`): `c576` is port 50550, `0a220283` is `10.34.2.131`, and
`80741f22` is `128.116.31.33` plus one.

## The engine's network thread is a worker realm (2026-12-03)

`tools/cdp_join.py --workerlog` dumps every attached worker realm's own
`__rbxlog`; the injection now uses `globalThis`, so it runs in a worker too.
Measured 2026-12-03 on a joined client, 13 realms:

| Realm call | Calls | First |
| --- | --- | --- |
| `rbx_wasm_rna_is_supported_js` | 1 | 2,060 ms |
| `rbx_wasm_rna_connect_js` | 1 | 2,060 ms |
| `emscripten_start_fetch` (another realm) | 242 | 56 ms |
| every other realm | 28–48 imports | — |

The engine's network thread is an `em-pthread` worker: it asks
`is_supported_js`, then calls `connect_js` (sample args `[1, 170373320,
62025520, 1, 286456864, 286456856, 286456860, 65536, 32, 1]`), and another
worker issues the engine's HTTP (`emscripten_start_fetch`, 242 calls). The
page realm reads **0** for both names, so the earlier "never calls
`connect_js`" was a page-only measurement, not an engine fact.

The engine's join body is two fields, sent from the worker:

```json
{"placeId":1818,"gameJoinAttemptId":"a588f138-e903-4c50-b2a9-ab4a3052a94b"}
```

and the reply is **9,882 B** with `status:2`, `jobId` and `joinScriptUrl`.
Control the same day: that same body sent with `curl` and only
`.ROBLOSECURITY` in the header returns HTTP 200 **`status:12`**, 208 B, no
`gameFqdn`, while the host's body (`playSessionId`, `browserTrackerId`,
`isTeleport`, `joinAttemptOrigin`) returns `status:2` with a real `gameFqdn`.
So the page's cookie jar, not the body, is what allocates on the engine's
route. The trigger to port is the engine's own worker call, not another
settings key.

### The cookie jar, the inline join script and the host's own client

Measured 2026-12-03 with the browser's jar read over CDP (`Network.getAllCookies`,
9 `.roblox.com` cookies: `.ROBLOSECURITY`, `RBXSessionTracker`,
`RBXEventTrackerV2`, `RBXSource`, `RBXcb`, `RBXcp`, `RBXRoute_sp`,
`GuestData`, `rbx-ip2`; values never printed):

| Body | Jar | HTTP | Bytes | `status` | `gameFqdn` |
| --- | --- | --- | --- | --- | --- |
| two fields | browser jar | 200 | 14,234 | 2 | absent |
| two fields | `.ROBLOSECURITY` only | 200 | 208 | 12 | absent |
| host six fields | browser jar | 200 | 14,163 | 2 | absent |

So the jar is what allocates, and the modern reply has **no `gameFqdn`** at
all. Its keys are `authenticationTicket`, `authenticationUrl`, `jobId`,
`joinScript`, `joinScriptUrl`, `joinTicket`, `message`, `queuePosition`,
`status`, `statusData`, and the inline `joinScript` object (70 keys) carries
`MachineAddress`, `NetStackPort`, `NetStackTokenValue` (32), `UdmuxEndpoints`
(1) and `ClientPort` — exactly what `src/http.c`'s `derive_fqdn` reads. A
`GET` on `joinScriptUrl` (`assetgame.roblox.com`, 1,523 chars) returned
**0 B**, so the inline object is the join data, and `joinTicket` is 2 chars
while `authenticationTicket` is empty.

### The draft is not the gate

Measured 2026-12-02 against qdmux: draft-02 SETTINGS, draft-07 SETTINGS and
no WebTransport SETTINGS each got `:status 200`, and the draft header is
answered or ignored — qdmux enforces neither. Chrome 158 offers only
`kDraft02`, so the beta's client and this host both use draft-02; the IETF
latest (draft-17) is not shipped in Chrome. A new draft cannot explain a
failed connect.

### The host's own WebTransport client (`WC_WT_CONNECT=1`)

Added 2026-12-03. `src/webtransport.c` exposed `wt_connect(url)` (the same
start the `rbx_wasm_rna_connect_js` import uses, with no engine rings), and
`weblox_http_wt_connect()` in `src/http.c` builds the real client's URL:

```
https://<gameFqdn>:<netstack port>/wt?X-Rbx-Capabilities=<caps>&X-Rbx-Close-Reason=utf8-v1
```

Built and run on `build-749` (200 turns, place 1818, `WC_PREJOIN=1`, exit 0):

```
[http] wt connect: https://dffcc33d…-0a220283-c576.80741f22.qdmux.roblox.com:50550/wt?X-Rbx-Capabilities=102dcbc750b3189e&X-Rbx-Close-Reason=utf8-v1
[wt] connect id=0 url=https://dffcc33d…:50550/wt?…
[wt] QUIC/h3 client created for dffcc33d…:50550
```

No `[wt] CONNECT` line followed in those 200 turns. A new client's
`ngtcp2_conn_get_expiry` does not fire the first flight, so `wt_conn_start`
now writes it explicitly. Re-run 2026-12-04 (`build-749`, 200 turns):

```
[wt] QUIC/h3 client created for 7f081e0a…:50550
[wt] first flight 1200 bytes
```

1200 B is the padded QUIC Initial; `wt_send_packet` logged no error. Still no
`[wt] CONNECT` and no `[wt] read pkt` line, i.e. the server never answered
the Initial, so the host's WebTransport port stops at the first flight and is
not proven. The engine's run was unchanged by the probe
(`submitStartGameTask: scrips are loaded`, `Waiting for an available server
err=-1`, `draws=36`).

`WC_COOKIE_JAR=1` builds the jar from `.ROBLOSECURITY` alone: one
`GET https://www.roblox.com/` sets `RBXSessionTracker`, `RBXEventTrackerV2`,
`RBXRoute_sp`, `GuestData` and `rbx-ip2` (6 cookies logged, 2026-12-03), and
a two-field body then answers `status 2` in 14,167 B instead of `status 12` in
208 B. With the jar the join reply also carried a real `gameFqdn`
(`[http] gamejoin status=2 http=200 … fqdn=b9fa28eb…qdmux.roblox.com`). The
host's own six-field body needs none of this.

O3 comparison (2026-12-04, same probe): `build-o3` also sends 1200 B and gets
`gamejoin status=2`, no `CONNECT`; `loop_ms=21684` vs `32420` on O0, but the
O3 engine is an older build (`joinScript` 4,639 B vs 4,654 B), so only the
join behaviour is a like-for-like comparison.

### The endpoint is not always qdmux, and it never answers

Two allocations on 2026-12-04 built different URLs from the same reply shape:

| Join reply | Client URL |
| --- | --- |
| `joinScript` with `MachineAddress`/`NetStackPort` | `https://<hash>-0a220283-c576.80741f22.qdmux.roblox.com:50550/wt?…` |
| `joinScript` with `MachineAddress` = `35.174.5.189`, `NetStackPort` = `62090` | `https://ec2-35-174-5-189.compute-1.amazonaws.com:62090/wt?…` |

The host resolves to IPv4 (`AF_UNSPEC` can hand back an IPv6 result that is
sent to and silently dropped, so the lookup now asks for `AF_INET` first and
logs `[wt] remote … family=IPv4`). Neither endpoint answered the host's 1,200 B
Initial: no `[wt] read pkt`, no `CONNECT`, and `send` reports no error. One
run aborted (exit 134) right after the engine's thread spawn with no error
text — cause unknown, not attributed to the transport. A browser with the
extension joined on 2026-12-04 (above), so this is a host result, not every
client.

Chromium's WebTransport is QUICHE, not ngtcp2, so the two clients are not
byte-identical; no Chromium checkout was inspected on this machine and the
transport-parameter difference is still unknown.

That browser join needs a WebGPU device. `WasmPlayer.js` picks WebGPU by default
(`W = k.renderer !== void 0 ? k.renderer === "webgpu" : Ut()`, `Ut` is
`WasmPreferWebGPU`) and has no GL fallback: `st()` throws and nothing catches
it, so `pt()` never reaches `WebClient.wasm`. Measured 2026-12-03 without
Vulkan switches, it logged `[WasmPlayer] Selected WebGPU` then
`[WasmPlayer] startup failed: Error: The browser did not provide a WebGPU
adapter.` after `WebClient.wasm.br` (HTTP 200, 23,893,138 B) and 25,085 flags,
and showed "Unable to start Roblox. Check the console and reload." With
`--enable-unsafe-webgpu --enable-features=Vulkan --disable-vulkan-surface`
(Chrome 158.0.8127.88, Mesa 25.0.7, Intel UHD 620 plus llvmpipe) the device
came up with `texture-compression-bc`, `-etc2`, `-astc` and the rest of the
page's required features; the page logged `[WasmPlayer] Engine channel set to
"production"`, made `[wasm-cors]`-tagged engine requests, opened
`wss://realtime-signalr.roblox.com/userhub/?id=`, and place 1818 rendered. "The
browser joins" above is therefore a WebGPU join, not a GL one. In
`tools/cdp_join.py` the access answer comes from `Fetch.fulfillRequest`, because
the CDP profile has no extension (`Extensions.loadUnpacked` returned `-32000
Method not available` on a page session). See
[`RENDERING.md`](RENDERING.md#the-page-picks-webgpu-and-throws-without-an-adapter).

### An archive and an asset list from different clients do not mix

A `build-static` configure still on `version-1ef59424f70d4932` against the `aef`
`data/meta.json` fails before any join:

```
[fetch] js_fetch_file …/version-1ef…/ExtraContent/models/InExperience/InExperience.rbxm want=15714082
… getCachedPatch: loading patch throws exception: readData error: OK 0 bad 0 fail 1 gcount 0 readsize 32 offset -1 flength -1 … << header
… Error: Error loading core scripts
[def] main_loop_iteration trapped: Uncaught exception
```

The `1ef` fsindex lists that file at **15,401,092 B** (the CDN serves exactly
that), and the `aef` fsindex lists **15,714,082 B**; `src/fetch.c:fetch_remote`
refuses a response whose length is not the requested `want`. Regenerate
`data/meta.json` from the **pinned** client's fsindex, and configure the build
that matches it; `PIN_WASM_VERSION` selects the base URL, so a stale build
directory is the way this happens.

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
cmake -S . -B build-749 -DWEBLOX_ENGINE_OPT=O0
cmake --build build-749 -j 8
WC_SETTINGS=/tmp/wc-settings-749.json \
WC_COOKIE_FILE="$HOME/mizg.txt" \
WC_PLACE=1818 WEBLOX_RUN_TURNS=200 ./build-749/weblox
```

`build-749` must be a directory configured against the pinned 0.749 bundle,
because `WEBLOX_ASSET_VERSION` is baked at configure time. Two switches change
the join path: `WC_PREJOIN=off` skips the host's gamejoin handoff, and
`WC_DEEPLINK=1` passes the loader's deep-link shape to `set_launch_params`.

`/tmp/wc-settings-1ef.json` is the live `WebClientApp` response with
`FFlagWasmPreferWebGPU=False` and `FIntWasmMemoryPages=32768`; it is not
committed. The cookie file is not committed either.

## The turn root dies on an unaligned atomic (2026-12-03)

Measured on the `aef` 0.749 O0 host, place 1818 (**Crossroads**, universe
13058, creator Roblox, from `games.roblox.com/v1/games?universeIds=13058`), with
the cookie from `WC_COOKIE_FILE` and `WEBLOX_RUN_TURNS=1500`:

```
[def] main_loop_iteration trapped: Unaligned atomic memory access
```

The trap fires at ~19.5 s (turn ~300), after `submitStartGameTask: scrips are
loaded`, and after it the engine makes **no further turn**: that 1,500-turn run
ends with `draws=11 clears=27`. gdb 16.3 (stopping only on
trap code 9, so the run is not slowed) pinned the trap:

| Site | Address | Caller |
| --- | --- | --- |
| `i32_atomic_rmw_add_shared_unchecked` (spinlock try-lock) | `0x534d270` | `w2c_WebClient_f146298` (`0x724c1d0`) |
| `i64_atomic_load_shared_unchecked` (tagged-pointer read) | `0x534dc70` | `w2c_WebClient_f146298` → `f146299` (`0x6cfd4b0`) |

The `i64` guest address was `0xf78906` with a guest memory base of
`0x7ffdf4600000`, and the bytes read looked like guest stack and pointer data.
The check is wasm2c's own: the generated `ATOMIC_ALIGNMENT_CHECK` compares
`addr % sizeof(t)` (natural alignment) and raises `WASM_RT_TRAP_UNALIGNED`. V8
rejects the same accesses in Node 20 (`i64.atomic.load align=3 @4` → "operation
does not support unaligned accesses"), so the access really is unaligned, not a
wasm2c artifact.

The host made only that trap non-fatal from 2026-12-03 to 2026-12-05:
`deps/wabt/wasm-rt-impl.c` logged at most 8 times and returned for
`WASM_RT_TRAP_UNALIGNED`, letting the generated helper fall through to the
atomic, which x86 executes. **That return was removed on 2026-12-05** because
Chrome rejects the access, so it is a real fault; every trap unwinds again (see
docs/FINDINGS.md). Measured while the return was in place: no `[trap]` line,
`draws=207 clears=144`, `RUN_TURNS=800`, and the frame capture at turn 400 was
still **100% black** (1366x699, 954,834 px). So the trap was not what kept the
frame black, and `rbx_wasm_rna_connect_js` was still never called.

### A changed runtime archive does not relink `weblox` (2026-12-03)

`cmake --build build-749` rebuilt `libwc_runtime.a` and left
`build-749/weblox` at its old timestamp while printing `Built target weblox`:
the executable links `wc_stubs`, and that interface does not carry the runtime
archive's timestamp. `touch src/main.c && cmake --build build-749` recompiles
one object and relinks. Check the executable's mtime after every change to
`deps/wabt/wasm-rt-impl.c`; a same-behaviour run is otherwise a stale binary.

## The main-thread futex import reported "timed out" instead of waiting (2026-12-03)

`w2c_env_0x5F_asyncjs_0x5FrbxFutexWaitMainJspi` is the engine's
`Atomics.waitAsync` bridge. The oracle is the pinned `WebClient.js`:

```js
function na(e, r, n) {
  return J.handleAsync(async () => {
    const t = n === 1/0 ? void 0 : n;
    const a = Atomics.waitAsync(_, e >> 2, r, t);
    if (a.async) { const i = await a.value;
      return i === "ok" ? 0 : i === "not-equal" ? 1 : 2; }
    return a.value === "ok" ? 0 : a.value === "not-equal" ? 1 : 2;
  });
}
na.sig = "iiid";
```

So it takes `(address, expected, timeout_ms)`, treats an infinite timeout as
`undefined`, and returns 0 for "ok", 1 for "not-equal" and 2 for "timed-out".

`src/futex.c` hands that to `weblox_atomic_wait_js`, which returned **2** for
an infinite wait reached from a host-stack callback (`src/atomics.c`) to avoid
parking a stack it could not suspend. The engine treats 2 as a spurious wakeup
and retries, so a 400-turn run logged

```
[futex] wait addr=15955912 want=2147483658 timeout=infms main=1 fiber=… key=0
```

**11 times consecutively**, with no `[def] root` or `[gl] draw` between them:
the turn was spinning and never returned to the host pump, so the mailbox could
not be drained and the join never advanced.

The host now blocks in `wait_for_value(…, service_callbacks=1)`: it pumps SDL
events and services the deferred queue (which calls
`_emscripten_check_mailbox`) every 4 ms while the wait is outstanding, so a
pending notify or a mailbox drain can finish. Measured 2026-12-03 after the
change, one 400-turn run:

```
[futex] wait addr=19754124 want=1 timeout=999.0ms main=1 fiber=… key=0
[fib] park key=4026531842 …
[notify] pump wake fiber=… key=4026531842 code=2
[wait ] park addr=19754124 want=1 deadline=2581962322 …
[log] [DFLog::RbxTransportWasmRna] Initialized WasmRna
```

74 `[futex]` and 80 `[wait ]` lines per run, 244 draws and 165 clears, 400
turns, exit 0 — and still **no** `rbx_wasm_rna_connect_js`, no
`NetworkClient`, no `[wt] connect`, frame black. The futex behaviour is one
real deviation fixed; the connect is still the open step.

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

## The engine is handed the page's join inputs and still never joins

Measured 2026-12-03 against `version-aef21dbbee1e453e` (`WC.h` 290,078 B,
`5f58ea91…`), place 1818, `WC_PREJOIN=1`:

- The host now makes the same calls the page's `WasmPlayer.js` makes, in the
  same order: `set_place_id`, then
  `set_launch_params({"userId":"2477467842","placeId":"1818"})` (the page builds
  that JSON from the account cookie), then `set_authenticated_user_id`, then the
  browser tracker id read from the `browserid` cookie that
  `RBXEventTrackerV2` leaves behind.
- The host injects the page's Join.ashx strings (`JoinScript` 4,633 B,
  `JobId` a UUID, `JoinTicket` 7,666 B, `JoinScriptUrl` ~1,500 B) into both the
  settings root and `applicationSettings`, under both key spellings.
- The run prints `[prep] launch params {"userId":"2477467842","placeId":"1818"}`
  and still never prints `GameJoinV2` / `NetworkClient`, and still logs
  `Waiting for an available server`.
- The engine reads 18 startup host-info keys (`osName`, `browserVersion`,
  `gpuRenderer`, `screenWidthPx`, `mobile`, …) and never asks for any
  join-related one.
- No engine HTTP request appears: the only `[http]` line is the host's own
  `gamejoin` POST, and the engine never imported `emscripten_start_fetch`
  (see `docs/IMPORTS.md`).

So the join input is not what is missing. The remaining gap is the *trigger*:
the engine has not started its join task. `UgcExperienceController: join:
initialized dm` runs on a worker thread (`start=531`, an empty stack), and the
300-turn 0.749 O0 run stopped at `submitStartGameTask: scrips are loaded`
without a join request. It is **not page code**: a joined client's join is the
engine's own `emscripten_start_fetch` from an `em-pthread` worker, with no
page `fetch()` among it, so the next step is the engine's own join reply
handoff, not another settings key and not a `WasmPlayer.js` call (measured
2026-12-03,
[the worker realm](#the-engines-network-thread-is-a-worker-realm-2026-12-03)).

## The engine reaches launchUGCGame and then waits

The 0.749 O3 host log (2026-12-03, place 1818, launch params and tracker
injected) shows the engine's own sequence:

```
[log ] launchUGCGame
[FLog::UgcExperienceController] UgcExperienceController: initialize:
[FLog::UgcExperienceController] UgcExperienceController: join: initialized dm
[LIFECYCLE] ugcGameLuaWillStart
[FLog::UgcExperienceController] submitStartGameTask: scrips are loaded
[asm] loading status source=gui-service msg="Waiting for an available server" err=-1 status=-1
```

`launchUGCGame` is printed by the engine itself: the string does not appear in
`WasmPlayer.js` at all. `WebPlayGameLaunch joinScriptUrl is empty` never
appears either, so that class is not reached. And no
`GameJoinUtil::joinGamePostStandard` line appears, which would print the join
URL and body — so the join request is never sent. `Waiting for an available
server` with `err=-1 status=-1` is the engine reporting a join it never
started, not a failed request; the same message appears without the prejoin
injection too.

The next step is inside `launchUGCGame`: find what makes it call
`GameJoinUtil` (the engine's string table proves it has
`joinGamePostStandard`, `joinGamePostGameInstance` and
`joinGamePostReservedServer`) and reach its worker's
`emscripten_start_fetch`, instead of only
`UgcExperienceController::initialize`. In the joined client that fetch runs
on an `em-pthread` worker, 242 times, and the same realm's RNA layer then
calls `rbx_wasm_rna_is_supported_js` and `rbx_wasm_rna_connect_js`.

### Remaining page calls ported (2026-12-03)

`set_account_locales` now runs after `set_preloaded_flags`, matching
`WasmPlayer.js` (the locale lives in the settings the flags install). The host
also calls `set_can_store_telemetry(1)` and `set_session_tracking(uuid, "[]")`,
which the page gates on `FFlagWebSessionTrackingPersistence2` (True in the live
blob). Measured after the change: `[prep] session tracking <uuid>` and
`bindings=35 failures=0`, places the calls in the page's order, and leaves the
join unchanged — no `GameJoinUtil`, no `NetworkClient`, still
`Waiting for an available server`. A real `browserTrackerId` (32 hex chars, as
`RBXEventTrackerV2`'s `browserid` would supply) was also tested and changed
nothing.

## The engine never starts its client network (2026-12-04)

Added 2026-12-04. Four gdb breakpoints on the network-start imports —
`w2c_env_emscripten_start_fetch`, `w2c_env_emscripten_websocket_new`,
`w2c_env_rbx_wasm_rna_is_supported_js` and
`w2c_env_rbx_wasm_rna_connect_js` — were set on a 20 s run with
`WC_PREJOIN=1`, `WC_COOKIE_FILE`, place 1818 and the Chrome UA. **None of
them was hit** (gdb printed the four breakpoint addresses at load and no
stop). The run reached

```
[http] gamejoin status=2 http=200 joinScript=4629 jobId=…
[prep] gamejoin injected: …
UgcExperienceController: join: initialized dm …
ugcGameLuaWillStart
UgcExperienceController: submitStartGameTask: scrips are loaded
[asm] loading status source=gui-service msg="Waiting for an available server"
```

so the join data reaches the engine but the engine's own join task never
starts. That matches the joined browser client, where the network imports
are a worker realm's and not the page realm's (see
[the worker realm](#the-engines-network-thread-is-a-worker-realm-2026-12-03)),
and the page realm there calls `emscripten_websocket_new` 4 times.

### The join's HTTP is a worker realm's, and that worker is never spawned (2026-12-04)

Measured 2026-12-04 in an attached Chrome against
`version-aef21dbbee1e453e`, 45 s run, with the worker log from
`tools/cdp_join.py --workerlog`.

The joined page runs **13 `em-pthread` realms**: 9 import 85 wasm exports and
4 import none. Exactly one realm, `F1A963D8…`, makes the join:

| Event in that realm | Time |
| --- | --- |
| `_embind_register_*` (~10 calls) | ~114 ms |
| `emscripten_runtime_keepalive_push` ×1 | 117 ms |
| `emscripten_asm_const_int_sync_on_main_thread` ×6, key `9186568` | 119 ms |
| `emscripten_start_fetch` ×309 | 121 ms |
| `_emscripten_fetch_get_response_headers` ×309 | 121 ms |
| `emscripten_fetch_free` ×309 | 312 ms |

Its join POST is `https://gamejoin.roblox.com/v1/join-game` with the two-field
body `{"placeId":1818,"gameJoinAttemptId":"<uuid>"}` → **HTTP 200, 9,921 B**
at 7,382 ms; the page realm sends only the `OPTIONS` preflight. The same realm
POSTs `https://assetdelivery.roblox.com/v3/assets/prewarm` with
`{"target":{"place":{"placeId":1818}}}` → **HTTP 400**. Key `9186568` is
`Gr[9186568]`, which warns
`[wasm-cors] engine sent non-allowlisted request header: …`.

The `keepalive_push` call site is `WC_11.c:285229`, in
`w2c_WebClient_f152990` — the engine's HTTP thread entry. It is reachable only
through the wasm2c function table, as `wrap_w2c_WebClient_f152990` at table
index **166,492**.

Our host reaches `keepalive_push` from a worker (`main=0`, one call), and
`_embind_initialize_bindings` now runs once per worker (10 prints), but
`f152990` is never spawned: the run creates 10 threads (`start=153721` ×1,
`start=531` ×8, `start=153932` ×1) against the page's 13 realms, gdb
breakpoints on `w2c_WebClient_f152990` and `w2c_env_emscripten_start_fetch`
never stop in an 18–20 s run, and the log never prints
`NetworkClient:Create`, `Transport selection` or `! Joining game`. The engine
still ends at `submitStartGameTask` / `Waiting for an available server`.

The engine does not call `emscripten_create_worker` (0 call sites in the
generated C), so the worker it wants is a pthread, not a JS worker.

#### The extra page realms are spare JS workers (2026-12-04)

`WebClient.js`'s `PThread.initMainThread` runs
`for (var e = 8; e--;) U.allocateUnusedWorker()` and then
`U.loadWasmModuleToAllWorkers()`, so **8 of the page's 13 `em-pthread`
realms are pre-created spares that load the wasm module**, not engine
threads. The engine's own `[pthread] thread #N` reaches 13 in the page and
our run creates 10 engine threads; that difference is therefore not a
missing engine thread by itself, and this file's earlier "three short"
reading is withdrawn. `_emscripten_num_logical_cores` is
`navigator.hardwareConcurrency` on both sides (8).

#### No JSPI fibre import is called in the host (2026-12-04)

`__asyncjs__create_suspended_fiber_js`, `__asyncjs__fiber_transfer_js` and
`__asyncjs__rbxFutexWaitMainJspi` are implemented in `src/fibers.c` and
`src/futex.c`, and the engine calls **none of them** in a 30 s host run
(0 calls each). The host therefore takes the synchronous path for every
suspending import; there is no host-side fibre resume to fix.

#### `isRuntime` was 1 in every worker (2026-12-04)

The page's `cmd:2` handler calls
`sn(ptr,0,0,1,0,0)` — `_emscripten_thread_init(tptr, isMainThread=0,
**isRuntime=0**, canBlock=1, 0, 0)`. Our worker glue passed `1` for
`isRuntime`, so every engine worker reported itself as the main runtime
thread. Fixed in `src/thread.c`; the host still creates 10 threads (10 roots,
0 failed) and still never calls `emscripten_start_fetch`.

#### The worker glue, as the page runs it

The page's `cmd:2` handler is
`_o(ptr), sn(ptr,0,0,1,0,0), U.threadInitTLS(), Fr(ptr), yr||(Fi(), yr=!0);
await mo(start_routine,arg)`, where `Fr` is `_emscripten_thread_mailbox_await`
and `Fi` is `_embind_initialize_bindings`. Three consequences, each now
implemented in `src/thread.c` / `src/mailbox.c`:

- `_embind_initialize_bindings` must run once per worker, **before** the
  start routine. Without it the worker's handler table is empty.
- `_emscripten_thread_mailbox_await` only **arms** an `Atomics.waitAsync` on
  the thread's mailbox word. Blocking there parks the worker before the start
  routine ever runs.
- `_emscripten_notify_mailbox_postmessage` must create the target's mailbox
  box, so a signal that arrives before the target first waits is not dropped.

### The Deno client joins; ours stops one step earlier (2026-12-04)

`build/deno-old` (out-of-tree Deno host, same `aef21dbbee1e453e` engine)
joined place 1818 on 2026-12-04. Its sequence, from
`WC_COOKIE_FILE=$HOME/mizg.txt ./deno-old/deno-old 1818`:

| Time | Line |
| --- | --- |
| 2.65 s | `setStage: (stage:Native)` |
| 4.44 s | `setStage: (stage:UGCGame)` |
| 4.45 s | `[xhr ] POST https://assetdelivery.roblox.com/v3/assets/prewarm -> 400` |
| 4.49 s | `submitStartGameTask: scrips are loaded` |
| 4.49 s | `[LIFECYCLE] joinGameSucceeded` |
| 4.64 s | `NetworkClient:Create` |
| 4.68 s | `! Joining game 'ddc45c2d-…' place 1818 at 10.32.38.225` |
| 4.71 s | `Transport selection: … selectedTransport=RbxTransport, rccPort=61191` |
| 4.81 s | `[draft02] constructed https://…qdmux.roblox.com:61191/wt?X%2DRbx%2D…` |
| 5.49 s | `[draft02] CONNECT {":status":"200",…}`, 12× `INCOMING STREAM ACCEPTED` |
| 5.57 s | `Connection accepted from 128.116.46.33|61191` |
| 6.49 s | `Time taken to initialize schema = 58.966270 ms` |
| 6.54 s | `Assigned peer id = 522` |

The engine's HTTP runs in a worker even here: the prewarm POST's
`[DFLog::HttpTraceError]` line carries thread tag `12`. The host side is
`page/xhr.ts`, which intercepts the engine's XHR for
`/v1/join-game*` and rewrites the reply (`patchJoin`); `page/worker.ts`
runs the stock mirrored `WebClient.js` in a real
`DedicatedWorkerGlobalScope`, so every `env` import is the JS glue's.

Against our C host on the same engine: `setStage(UGCGame)` is reached
(15.0 s), then only
`loading status source=gui-service msg="Waiting for an available server"` —
no `joinGameSucceeded`, no `NetworkClient:Create`, no
`emscripten_start_fetch`. So the two hosts agree up to
`submitStartGameTask`, and the engine's own join task is where ours stops.

**A wrapped import must keep its `sig`.** The page wraps the suspending
imports with `WebAssembly.Suspending`, using each glue function's `.sig`
property (`We[k].sig`). Wrapping `We[k]` in a plain function for tracing
(dropping `.sig`) stalls the engine before `setStage(Native)`: measured
3 runs, 0 lifecycle events, only heartbeats. Removing the wrapper (or
keeping the properties with `Object.assign`) joins again on the first
attempt. Any host that wraps those imports has to preserve `sig`.

The Deno client also flakes in early init (the README records it): 3 of 9
runs on 2026-12-04 printed no lifecycle line at all, so retry before
reading a no-join run as a result.

### The live gamejoin is a real allocation (2026-12-04)

Measured against `https://gamejoin.roblox.com/v1/join-game` with the Chrome
158 UA and the session cookie:

| Body | `rbx-user-agent` | HTTP | Bytes | `status` | `jobId` | `gameFqdn` | token |
| --- | --- | --- | --- | --- | --- | --- | --- |
| six fields | `Roblox/Web` | 200 | 14,064 | 2 | 36-char GUID | present | 32 |
| six fields | `Roblox/Darwin` | 200 | 13,863 | 2 | 36-char GUID | **null** | 24 |
| two fields | `Roblox/Web` | 200 | 14,076 | 2 | 36-char GUID | present | 32 |

`/v1/join-game-instance` answers **HTTP 200, 222 B, `status=5`** with no
`jobId` and no `gameFqdn`, with both user agents. The reply's keys are
`authenticationTicket` (0 B), `authenticationUrl` (0 B), `jobId`,
`joinScript` (70 keys), `joinScriptUrl` (1,489 B), `joinTicket`
(`{EncryptedServerFields, SerializedClientFields}`), `message` (null),
`queuePosition` 0, `status` and `statusData` (null); the inline
`joinScript` carries `gameFqdn` (72 B), `NetStackConfig` (214 B),
`NetStackPort` 64693 and `NetStackTokenValue` (32 B).

With that fqdn the host's qdmux CONNECT probe (`WC_WT_CONNECT=1`,
`https://<gameFqdn>:<port>/wt?X%2DRbx%2DCapabilities=<caps>`) still gets
`:status 200` and `x-rbx-capabilities` back, so the route is accepted
before the engine starts.

### Worker constructors are not the trigger (2026-12-04)

Tested with `WC_WORKER_CTORS=1`: running `__wasm_call_ctors` in each worker
re-enters `emscripten_init_main_thread_js` five times and the run never
reaches `launchUGCGame` (`draws=0`, no `join:` line). The block was
removed; workers still get only `_emscripten_thread_init`/`_tls_init`, as
before. A live snapshot at 12 s shows each `weblox-worker` parked in
`wait_for_value` (futex) inside `w2c_WebClient_f401`, so the engine's own
threads are waiting, not blocked in the host.

### The WasmRna gate and the missing first fetch (2026-12-04)

Thread lists, oracle `[pth]` against host `[thread]`: the oracle creates
`153721`, `531` ×8, **`138141`** (WasmRna, ~1.5 s), `153932` (experience
coordinator) and `155887` near the join. The host creates `153721`, `531` ×8
and `153932` — no `138141`, no `Initialized WasmRna`.

That thread is gated by one guest byte at **8798260**. It is read in exactly
one place (`WC_0.c:2710599`); when it is not 1 the engine skips the block that
builds the WasmRna singleton and calls `__pthread_create_js`. The engine writes
the byte itself while `LoadFlags` parses settings:

| Settings source | Bytes | `applicationSettings` keys | `LoadFlags` | byte 8798260 | `start=138141` |
| --- | --- | --- | --- | --- | --- |
| host stub in `src/prepare.c` | 206 | 3 | 19.8 ms | 0 | no |
| stale cached blob (2026-11-25) | — | 24,588 | 474.4 ms | 0 | no |
| live `WebClientApp` blob | 1,450,045 | 25,098 | 438.7 ms | 1 | **yes** |

The live blob is `GET https://clientsettingscdn.roblox.com/v2/settings/application/WebClientApp`
with the Chrome 158 UA. `WC_FORCE_RNA_FLAG=1` (`src/thread.c`) writes the byte
from the host and reproduces the thread without the blob, which is how the
gate was proven.

The blob also carries `FFlagWasmPreferWebGPU=True`. With it, the engine takes
the WebGPU path and has no device: `Mode 4 failed: WebGPU browser device was
not initialized`, `RenderView is NULL`, `[gl] draws=0 clears=0`. WasmPlayer
pins `FFlagWasmPreferWebGPU` from the `renderer` URL parameter; overriding it
to `False` and re-running gives WasmRna at 2.7 s, `draws=464 clears=305`.

##### What the engine actually sends

URLs read from the oracle's `emscripten_fetch_t` (`[fetch~]`: URL at +8,
method at attributes +108), in order:
`apis.roblox.com/matchmaking-api/v1/client-status`,
`apis.roblox.com/realtime-replay-api/v1/config`,
`ephemeralcounters.api.roblox.com/v1.1/Counters/BatchIncrement`,
**`gamejoin.roblox.com/v1/join-game`**,
`assetdelivery.roblox.com/v3/assets/prewarm`, then
`experience-signals-ingest`, `ecsv2.roblox.com/client/pbe`,
`economy.roblox.com`, `thumbnails.roblox.com`, `contentdelivery.roblox.com`.
The gamejoin POST precedes `UgcExperienceController: submitStartGameTask`
(7.99 s in the measured run), so the engine performs the join itself.

The host calls **none** of them: `[http]` in a 30–40 s run contains only the
host's own `GET users.roblox.com/v1/users/authenticated`. `WC_PREJOIN=off`
changes nothing, so the injected `joinScript`/`jobId` keys are not what
suppresses the engine's request.

##### The canvas is black in the oracle too

Frames dumped from the Deno client with `WC_DUMP=1`: at 4 s (800×600) and
12 s (1366×701) the images contain **0 non-black samples** (~5,000 and ~9,900
sampled pixels). "Joining server" / "Waiting for an available server" is the
page's DOM overlay (`window.__onEngineLoadingStatus`), not engine canvas
output. A black window before `join:` is faithful in both clients.

##### Realtime socket

The oracle's `wss://realtime-signalr.roblox.com/userhub/?id=` fails at once
(`ws: 0 … WebSocket error`) and SignalR reconnects four times while the join
proceeds. The host's upgrade succeeds, the engine sends no SignalR handshake,
and `join: initialized dm` is delayed until the handshake times out (16 s).
`WC_WS_FAIL=1` makes `emscripten_websocket_new` fail like the oracle; the join
timing does not improve, so the socket is a symptom, not the gate.

## A worker→worker mailbox wake starts the first request (2026-12-04)

Measured 2026-12-04 against `version-aef21dbbee1e453e-RobloxWebClient` on both
clients. This replaces the earlier working assumption that the engine's first
fetch was woken by a WebSocket event.

### The socket is not on the join path (control)

`build/deno-old/main.ts` gained `WC_FAKE_WS_SILENT=1`: the fake socket is
created and receives its callbacks, but never fires `open`, `error`, `message`
or `close`. The oracle still joined:

```
[fetch~]  https://apis.roblox.com/matchmaking-api/v1/client-status   (3.8 s)
[fetch~]  https://gamejoin.roblox.com/v1/join-game
UgcExperienceController: join: initialized dm                        (5.0 s)
[LIFECYCLE] joinGameSucceeded
```

So the host does not need to replay socket events to start the network; the
earlier WS work (event layout, connect-only retention, mailbox dispatch) was
necessary for the SignalR path but is not the join gate.

### What actually starts the first request

The oracle's first fetch runs inside `check_mailbox` on a worker after a
worker→worker post:

```
[mbx~] _emscripten_notify_mailbox_postmessage 65708112,30968896
[mbx2~] worker->main {"cmd":4,"target":65708112}
[mbx2~] main->worker {"cmd":4,"target":65708112}
...
dispatchWorkerMessage -> nr -> check_mailbox -> emscripten_start_fetch
```

`65708112` is the target worker's TCB, `30968896` the posting worker's. The
post is made from the posting worker's start routine immediately before
`emscripten_exit_with_live_runtime`. `[mbx2~]` is a temporary tracer in
`page/env.ts` around the engine `Worker` shim; it saw exactly one such post in
a 15 s run.

The host originally logged no post whose target was a worker TCB: all of them
were `target=15950528` (main), and the only `[http]` line was the host's own
`users.roblox.com` probe. That changed on 2026-12-04 once parked workers stopped
being destroyed; see below.

### Worker dispatch: the parked root was freed (corrected 2026-12-04)

An earlier revision of this file concluded that the first worker never
dispatches and that the TLS/fibre bookkeeping was suspect. Both conclusions
were wrong. The `[futex] … main=1` line is the **main** thread's own
`memory.atomic.wait32` for its parked root, and `main=1` is correct for it.
Measured with `WC_TLS_LOG=1`: every worker's guest `pthread_self()` equals the
TCB passed to `_emscripten_thread_init`, and
`_emscripten_notify_mailbox_postmessage`'s `self` equals `pthread_self()` on
every call.

The real gap was in `src/thread.c`: when a worker's root parked, the host freed
that worker's instance and wasm thread. The WasmRna worker (`start=138141`)
parks at ~1.6 s right after `Initialized WasmRna`, and the HTTP worker
(`start=153932`) parks after its start routine; both were destroyed at that
moment, so later mailbox posts had no thread to run on. Parked roots now keep
their instance and run a service loop over their own mailbox (`start root done …
servicing mail`), unconditionally (no `WC_KEEP_WORKERS` switch). After this
change the engine makes its own HTTP requests and reaches the join path; no
main→worker replay is needed.

### Join succeeds (measured 2026-12-04)

A default run (`WC_PLACE=1818`, settings `WC_SETTINGS=/tmp/wcsettings-live-webgl.json`,
`WEBLOX_RUN_MS=36000`) now posts
`https://gamejoin.roblox.com/v1/join-game` and logs
`[LIFECYCLE] joinGameSucceeded` about 15 s into the run, then exits 0. This was
reproduced 3/3 times. The join API path also explains the earlier 403: a
synthetic launch JSON (`{"userId",…,"placeId":…}`) via `set_launch_params`
made the engine take the `POST gamejoin.roblox.com/v1/play-with-user` path,
which returned 403. The synthetic launch params were removed from
`src/prepare.c`; only an explicit deep-link launch JSON still calls
`set_launch_params`.

### WebTransport connects but no DataModel (measured 2026-12-04)

**Corrected later the same day:** the DataModel now arrives. See
[DataModel arrives](#datamodel-arrives-the-transport-belongs-to-the-wasmrna-worker-2026-12-04)
at the end of this file; the paragraphs below record the state before the
owner-thread and ring fixes.

Once join returned, the engine opened a WebTransport session. Three host bugs
were fixed to get as far as a live HTTP/3 session:

- the certificate pin digest is **base64** in `WebClient.js` (`atob`), not hex;
  `wt_pin_matches()` now compares both encodings. The
  `certificate pin mismatch` and `ERR_CRYPTO` reads are gone.
- `rbx_wasm_rna_on_connect_success` takes **two** arguments
  (`id, maxDatagramSize`); the host passed one. It now passes **1149**, the
  value the Deno client reports (`sessionId 0 maxDG 1149`), not the 1200 frame
  limit: the engine sizes its hello datagram from this number and 1200 does not
  fit a QUIC datagram frame. (This text said 1200 when it was written; the
  1149 value was measured later on 2026-12-04.)
- `wt_set_signal` was never wired, so `[wt] signal …` was only a log line. The
  signal path now invokes the engine's embind binding on the connecting
  worker's instance: `[embind] call rbx_wasm_rna_on_connect_success(2) -> ok`.

Measured result: `[wt] opening h3 CONNECT`, `:status: 200` with
`x-rbx-capabilities: 1a2ddbc750f3189e`, then the embind callback succeeds. The
world still does not load: no `rbx_wasm_rna_open_stream_js`, no
`rbx_wasm_rna_on_stream_accepted`, and the only traffic afterwards is 42–68 B
QUIC ACK/keepalive datagrams. The render side logs `No DM yet` at ~15 s; a
60 s run reaches `draws=0` (116 in an earlier run) and an in-context
`glReadPixels` capture is 100 % black. `WC_CLEAR_RED=1` makes the same capture
100 % red, so the readback and the clear path are sound and the missing piece
is the game-session DataModel, not GL.

Further measurement (2026-12-04) narrowed the gap to the worker run loop. The
qdmux connect is requested by worker TCB `31286568` and executed on main
(`[wt] connect owner … main=1`); the embind call on main returns
`[embind] call rbx_wasm_rna_on_connect_success(2) -> ok`. After it, the worker
is still inside `memory.atomic.wait32`: `[futex] worker ptr=31286568
addr=… want=1720 timeout≈10 s` re-waits with the same value, and none of
`open_stream_js`, `write_stream_js` or `send_datagram_js` is called. Delivering
the turn by waking every blocking wait of that worker from the mailbox signal
was tried: the worker only re-waited (10 s timeouts) and the run ended with
`draws=0`. That wake was reverted. The remaining work was to deliver the
mailbox turn the way Emscripten's `postMessage` does (wake the mailbox word and
run `check_mailbox`), not to notify unrelated futexes — that is what the
section below records.

### DataModel arrives: the transport belongs to the WasmRna worker (2026-12-04)

Measured on `build-749` with place 1818, `WC_WT_STREAM_LOG=1`, 35–45 s runs.
The joined session now produces a DataModel. What was wrong, in order of
causality:

#### `emscripten_async_call` must run on the calling worker

The engine schedules the connect kickoff as `emscripten_async_call(fn=138142,
arg=1, 0)` from the WasmRna worker; the host logged `[def] async_call … main=0
ptr=61749088`. `src/deferred.c` filed it in the single main queue, so
`rbx_wasm_rna_connect_js` ran on main (`[wt] connect owner … main=1`) and the
engine's C++ transport object was created in the wrong realm: the follow-up
`on_connect_success` reached main, not the worker, and the engine never sent
its hello. A browser runs `setTimeout` in the calling realm, so the host now
keeps a thread-local queue per worker; the worker's wait loop and harness loop
drain it on the worker's own instance. `[def] worker run fn=138142 ptr=61749088`
is the measured proof.

#### Callbacks run on the connection's owner thread

`connect_js` records `pthread_self` of its caller. Every host-to-engine event
for that connection (`on_connect_success`, `on_handshake`,
`on_stream_accepted`, `on_stream_fin`, `on_receive_ring_slot`, datagram
acked/lost, close complete) goes through `wt_signal_owner()`: if the caller is
the owner it runs inline, otherwise it is copied to a bounded queue, the owner's
mailbox is signalled, and `weblox_wt_dispatch_pending()` invokes embind with
that worker's instance. Ring writes use the same path, so the engine's ring
counters are only touched in the realm that created the transport.

#### The receive-ring protocol

From `.cache/js-749/WebClient.js` (`vi`, `un`, `pr`, `gi`):

| Item | Value |
| --- | --- |
| `receiveKind` | `0` = stream data, `1` = datagram (`const qe=0,ln=1`) |
| slot index | `head % receiveSlotCount`; head is a counter, not a byte offset |
| head update | `Atomics.store(HEAP32, headPtr>>>2, head+1)` after the copy |
| `receive_ring_consumed_js(id, stream, count)` | third arg is the **stream id**, not a count; the engine advances the tail |
| datagram on a full ring | dropped (`droppedDatagrams++`), not buffered |
| stream on a full ring | kept as `pendingChunk` and retried on `receiveRingConsumed` |

Two host mistakes followed from this: the host used kinds 1/2 and wrote the
consumed callback's third argument into the tail. The first made every
replication chunk arrive marked as a datagram; the second produced
`head=5 tail=15` and 32 `Invalid WASM receive ring slot` errors in one 40 s
run. Both are fixed; a `ring full` event now buffers the chunk in host memory
(`WT_CHUNK_LIMIT` 8 MiB) and flushes it on the owner when the engine consumes.
The embind binding `rbx_wasm_rna_on_receive_ring_slot` is registered as
`argc=5 sig=vpiiiii`, so `weblox_embind_call` needed a case 5 (it had 0–4 and
7); until then every slot logged `unsupported signature`. `argc=4` (close
callback) and `argc=17` (`vpidddddddddddddddd`, connection stats) are handled
too, and the argument array was raised from 8 to 20.

#### Measured sequence after the fixes

```
[wt] connect owner ptr=61749088 main=0
[wt] open_stream_js id=1 sid=2 … sid=46      (12 streams; 7-byte writes logged for the first five)
[wt] send_datagram_js id=1 len=45
[wt] CONNECT accepted: status=200 draft=(none)
[wt] signal stream_accepted id=1 sid=23 … 59 (11 server uni streams)
[log] Time taken to initialize schema = 114.498306 ms
[log] Assigned peer id = 75
```

Runs vary: schema 114.5/135.2/181.1 ms, peer id 75/77/94, GL draws 7–173 in
35–45 s runs.

#### Still open: a null `call_indirect` after peer assignment

Right after `Assigned peer id`, `main_loop_iteration` traps with
`Invalid call_indirect or return_call_indirect`. GDB puts it in
`w2c_WebClient_f993` (called from `f1032` ← `f146303`), which loads an i32
function index from a guest address, bounds-checks it against the table, checks
type `t4`, and calls it. The loaded index is **0** and table entry 0 is null.
The read is on a wasm stack address, so this is an engine callback object whose
target is empty, not a transport slot. A capture at frame 500 after the trap
reports `[gl] readpixels 1366x699 err=0 px0=000000` and is 100 % black, so the
frame is genuinely black rather than a readback failure (`WC_CLEAR_RED=1`
still yields 100 % red). Finding which callback should have been installed is
the remaining work for a visible world.

#### Corrected 2026-12-04: two traps, and the frame is black for another reason

Two GDB sessions on `build-749` (place 1818, 30–35 s, breakpoint on
`wasm_rt_trap` with code 6) show that the paragraph above is only half right.
The index-0 read was measured in a stop where `frame 2` was **`f4569`**, not
`f993`, so it was a different local; and the trap that fires most often is a
second one. Both are caught by `turn_root`, the loop continues, and no frame
after the trap draws.

**Trap A (most runs): `f553` → `f4597` → `f4569`.**

```
#0 wasm_rt_trap
#1 func_types_eq_slowpath
#2 w2c_WebClient_f4569        (checked indirect, expected type t0)
#4 w2c_WebClient_f4597        (the type-erased invoker wrapper)
#6 w2c_WebClient_f553         (the task dispatcher)
#7 main_loop_iteration_0
```

`f553` loads a funcref index from `*(u32*)(V & ~7)`, picks the argument `A` or
`*(u32*)A` from bit 1 of `V`, and calls the invoker. `f4597` treats that
argument as a box: it copies `box[8..]` to its guest stack at `S+0x18` and
`S+8`, and calls the invoker with `(S+0x18, S+8, 0.0, refcount)`. `f4569`
takes its first capture `v = *(u32*)(S+0x18)`, computes `(v & ~7) + 8`, reads an
i32 there and calls it as type `t0` — so the first capture must be a tagged
object with a funcref at `+8`.

Dumped box at the trap (guest memory, `f4597`'s p0 = `0xa8345e8`):

| offset | value |
| --- | --- |
| `+0x00` | `0xe2b` |
| `+0x04` | `0x00f37664` |
| `+0x08` | `0x0956eb60` |
| `+0x0c` | `0x09f58340` |
| `+0x10` | `0x07cc5210` |
| `+0x14` | `0x09f50a30` |
| `+0x18` | `0x0d193a86` |
| `+0x1c` | `0x403201fa` |
| `+0x20` | `2` |
| `+0x38` | `rbxasset://fonts/BuildersSans-Regular.otf` (ASCII) |

So the box is a **font-loading job**, and its first capture (`box[8]`) is a
heap pointer, not the tagged object `f4569` expects. In another run the same
capture was `0x13f25f`, a `char*` into the module's static domain list
(`.com\0*.roblox.com\0…`, whose bytes at `+8` are `oblo`), i.e. a string where
the invoker reads a funcref index. The invoker and the captures do not belong
to the same job.

**Trap B: `f993` ← `f1032` ← `f146303`.** `f993`'s wasm signature is
`(i32,i32,i32,i32,i64)`; it reads `index = *(u32*)p2` and calls
`table[index](p1 + 0x10, 0)`. `p2` is a stack address (e.g. `0x1dd4d38`, just
below a worker's stack top `0x1dd4e50`); one stop showed `*(u32*)p2 = 0` while
the same frame reached from `main_loop_iteration` had a non-zero index.
`f146303` is reached both from the main loop (`f146294 ← f4569`) and from a
worker start (`f8058 ← f140071`), so this is shared task code, not the
main-loop turn.

Neither box is produced by an implemented host import: the font box is built on
the engine's own heap/stack and the only host data in it is the asset path. The
mismatch is engine-internal; patching a host callback would hide it.

#### Why the frame is black: no replicated content arrives

`build-749` logs only four `FLog` messages after `Assigned peer id`
(`onServiceProvider`, `Join snapshot timer`, `DataModelPatchConfigurer
OTAPollingEnabled`). The Deno oracle, same place and same client version,
logs the **server handshake result** instead:

```
FLog::Output: Server RobloxGitHash: 1842acff96902958edbe0e9f65b21a7382408447
FLog::Output: Server Prefix: 0.749_20261204T150500Z_RCC_7723d
FLog::Graphics: Terrain TextureArray 512x512, arraySize: 37, mip: 10
FLog::Output: Wrap-deformer fetching meshes resulted in error.  Skipping follow-on stages.
```

Our host never prints the server hash, the prefix or the terrain texture array,
so the client is still an empty world: 25–75 draw calls reach an empty scene
and every pixel stays zero. The DataModel object exists (`[onServiceProvider]
dm=0x…`), but no replicated instance/terrain data reaches the renderer. This,
not the `call_indirect`, is why the frame is black.

The transport is asymmetric after peer assignment: a 40 s run logs **5**
`send_datagram_js` calls in total (18, 21, 21, 24 and 27 B, all in the
handshake window), **0** outbound stream writes, and **837** inbound datagrams
(`[wt] datagram in`, 395–800 B each) that the engine consumes
(`rbx_wasm_rna_on_receive_ring_slot`). The direction that carries the world is
arriving, so the open question is what the client never sends or never accepts
before it materialises; the join handshake itself is complete.

#### Browser extension parity (2026-12-04)

`glGetString(GL_EXTENSIONS)` used to return the driver's desktop list: **164**
names on this Mesa UHD 620, including `GL_EXT_shader_framebuffer_fetch`,
`GL_MESA_*` and `GL_NV_*`. A page never sees that list: Emscripten's shim is
`getSupportedExtensions()`. Measured with headless Chrome on this machine
(WebGL2, SwiftShader): **30** names — `EXT_clip_control`, `EXT_color_buffer_float`,
`EXT_conservative_depth`, `EXT_depth_clamp`, `EXT_float_blend`,
`EXT_polygon_offset_clamp`, `EXT_texture_compression_bptc`,
`EXT_texture_compression_rgtc`, `EXT_texture_filter_anisotropic`,
`EXT_texture_mirror_clamp_to_edge`, `NV_shader_noperspective_interpolation`,
`OES_draw_buffers_indexed`, `OES_sample_variables`,
`OES_shader_multisample_interpolation`, `OES_texture_float_linear`,
`OVR_multiview2`, `WEBGL_clip_cull_distance`,
`WEBGL_compressed_texture_astc`, `WEBGL_compressed_texture_etc`,
`WEBGL_compressed_texture_etc1`, `WEBGL_compressed_texture_s3tc`,
`WEBGL_compressed_texture_s3tc_srgb`, `WEBGL_debug_renderer_info`,
`WEBGL_debug_shaders`, `WEBGL_lose_context`, `WEBGL_multi_draw`,
`WEBGL_polygon_mode`, `WEBGL_shader_pixel_local_storage`,
`WEBGL_stencil_texturing`.

`src/gl.c` now keeps only names from that list (plus the `WEBGL_*` → native
aliases). Measured: `[gl] extensions webgl2=8 native=164`, and the engine's own
dump changed from ~100 desktop names to `WEBGL_clip_cull_distance
WEBGL_compressed_texture_astc WEBGL_compressed_texture_etc1
WEBGL_compressed_texture_s3tc WEBGL_debug_renderer_info WEBGL_debug_shaders
WEBGL_lose_context WEBGL_multi_draw`. The four
`DefaultUnifiedPlasticVS81100001/40100001/81100007/40100007` “not available”
errors did **not** change and the frame stayed black, so this list is not the
shader-permutation trigger; the parity fix is kept because it is what the
browser reports.

#### Local gates added (2026-12-04)

- **`tools/dm_smoke.py`** runs a real join and asserts join, schema, DM and a
  non-black frame. Measured on 2026-12-04: `DM_SMOKE_FAIL: nonblack`, with
  `join/schema(peer=1024)/dm/draws=25` passing and `nonblack=0 of 954834`.
  On 2026-12-05 the host readback reports `nonblack=954834/954834` and the
  window shows the scene; `tools/dm_smoke.py` itself was not re-run in this
  session. It needs a session cookie, so it is not a hosted-CI leg.
- **Source mode.** `build-o0` is configured `WEBLOX_ENGINE_MODE=source`,
  `WEBLOX_ENGINE_OPT=O0`, with the generated C extracted (2.3 GB, 96 TUs).
  `cmake --build build-o0 --target webloxhost -j 4` builds `libwebloxhost.a`
  with `WEBLOX_SOURCE_MODE=1`, and one engine TU was compiled through the
  project's own rule:
  `make -C build-o0 -f CMakeFiles/wc_generated.dir/build.make CMakeFiles/wc_generated.dir/engine/WC_20.c.o`
  → 19 s, 11,897,160 B object. The full source link was **not** run in this
  session (it needs all 96 TUs), so source mode is compile-checked, not
  end-to-end verified here.
