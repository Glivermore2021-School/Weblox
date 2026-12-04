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

## Update 2026-12-03: one third-party stack, no OS APIs

The transport libraries are the same on every host: **ngtcp2 + nghttp3 +
OpenSSL**, with ngtcp2 and nghttp3 from the pinned tarballs and OpenSSL from
the platform's installed library. Windows used to fall back to the no-op path
because ngtcp2 has no Schannel backend; that gate is gone.
`cmake/Dependencies.cmake` now builds the OpenSSL backend on Windows too, and
`.github/actions/verify-toolchain` installs the full OpenSSL package (hosted
Windows images have shipped only the light runtime, with no headers;
`actions/runner-images#371`, `#7283`) and exports `OPENSSL_ROOT_DIR`.

macOS Network.framework was rejected for the same reason: it would replace
only QUIC+TLS, still leave HTTP/3 to nghttp3, and make the host's transport
depend on the OS version (`NWProtocolQUIC` needs macOS 12+, datagrams macOS
26+) instead of one pinned library everywhere. There is no OS-specific
fallback to maintain.

This decision is not yet measured on Windows: no run has linked
`libngtcp2_crypto_ossl` there. The first pinned-image run is the measurement;
record its result here and in the README instead of assuming the stack is
live.

## Update 2026-12-04: the browser joins with the extension, the host still does not

Chrome 158's own join **without** the `keep-play` extension fails on the
direct allocation (`ec2-35-174-5-189.compute-1.amazonaws.com:62090`): the
server answers the Initial with two Retries and then a 57 B Initial that
carries only an ACK — no ServerHello — and Chrome closes with
`No recent network activity after 4000522us. Timeout:4s` (the page's error
279). The host's own client gets further (ServerHello + 631 B Handshake) and
stops at the unanswered h3 CONNECT.

That capture is not the endpoint's universal state: with the `keep-play`
extension loaded, the same Chrome version joined place 1818 twice on
2026-12-04 (see
[`JOIN.md`](JOIN.md#the-restored-extension-still-joins-2026-12-04)). The host
still never joined, so the missing piece is still on the host side; which of
the gate answer path, the profile or the endpoint's state separates the two
browser runs is unmeasured. Do not re-evaluate `libwtf` from the no-extension
capture alone.

Five WebTransport implementations already failed identically at the session
layer on 2026-11-25 (`build/deno-old/INVESTIGATION.md`), and that was traced
to the gamejoin identity, not the transport.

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
