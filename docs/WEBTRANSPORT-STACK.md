# WebTransport stack: what exists, and why this host keeps ngtcp2 + nghttp3

Researched 2026-12-02. The question was whether a ready-made C WebTransport
implementation can replace `src/webtransport.c`. The answer is **no drop-in for
this stack**, because nghttp3 deliberately implements HTTP/3, not the
WebTransport session layer.

## What the host already has

`src/webtransport.c` is built on **ngtcp2** (QUIC transport) and **nghttp3**
(HTTP/3). It owns:

- the draft-02 SETTINGS (`SETTINGS_ENABLE_WEBTRANSPORT = 0x2b603742`,
  `SETTINGS_ENABLE_CONNECT_PROTOCOL = 0x08`, `SETTINGS_H3_DATAGRAM = 0x33`);
- the extended `CONNECT` request (`:protocol: webtransport`,
  `sec-webtransport-http3-draft02: 1`) and the `sec-webtransport-http3-draft:
  draft02` response check;
- the unidirectional stream prefix (`0x54`) and bidirectional signal (`0x41`);
- RFC 9297 quarter-stream-id DATAGRAM framing.

nghttp3 has **no WebTransport layer and no custom-SETTINGS API** (upstream
issue #501). The session framing is necessarily host-side on this stack.

## Off-the-shelf options checked

| Option | Language / QUIC | WebTransport draft | Fit |
| --- | --- | --- | --- |
| [`libwtf`](https://github.com/andrewmd5/libwtf) | C, MsQuic | draft-02, draft-07, draft-15 | A complete C library, but it replaces MsQuic for QUIC/H3 and does not use ngtcp2/nghttp3. Linux support is through MsQuic's platform layer; this host would carry a second QUIC stack and its build. |
| [`picoquic` / `picowt`](https://github.com/private-octopus/picoquic) | C, picoquic | experimental WebTransport | Also replaces QUIC and H3; picoquic's WebTransport API is experimental and draft-shaped, not a drop-in for ngtcp2/nghttp3. |
| Chrome QUICHE | C++ | draft-02 | C++/Bazel/Abseil/BoringSSL/Protobuf, little-endian only. Not a C11 host dependency; already rejected for the same reason in the curl/QUIC decision. |
| curl `quiche` backend | Rust | — | curl marks it experimental; the host links curl but uses ngtcp2 for QUIC, so this is not a transport API the host can call. |

`libwtf` is the closest to a turnkey C answer. It is still a **different QUIC
stack**: adopting it would delete the ngtcp2/nghttp3 integration, not wrap it.
The host would gain MsQuic's build and platform surface, and it would still need
the Roblox-specific pieces (join ticket/capability URL, certificate pins from
`joinScript`, `rbx_wasm_rna_*` callbacks, the receive ring). Those are the parts
that are actually Roblox-specific; the draft-02 wire header is small by
comparison.

## Decision

Keep **ngtcp2 + nghttp3 + the host-side draft-02 layer**. It is already the
same stack curl uses, it is C, and the remaining gaps (custom SETTINGS, stream
mapping) are local to `webtransport.c`. Revisit `libwtf` only if ngtcp2/nghttp3
blocks a required draft feature, not merely to remove the host's framing code.

## What "hand it to the wasm" does and does not mean

The 0.749 engine does **not** call `gamejoin` and does not open the WebTransport
socket itself. It calls the `rbx_wasm_rna_*` imports; the browser's native
`WebTransport` object sits behind those imports. On this host, those imports are
the C transport above. The wasm does parse the injected `joinScript` and decides
when to connect, but by 2026-12-02 it never reaches
`rbx_wasm_rna_connect_js` in the measured runs. See
[`JOIN.md`](JOIN.md) for the measured join timeline.

`gameFqdn` is **not crafted** when the server supplies one. With
`rbx-user-agent: Roblox/Web`, gamejoin returns a real `…qdmux.roblox.com`
hostname for the measured places; `src/http.c:patch_join` preserves it and the
derivation is only a fallback. The global User-Agent policy is in
[`../README.md`](../README.md#one-user-agent-policy-for-every-host-request).
