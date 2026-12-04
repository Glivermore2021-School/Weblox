// WebTransport imports (Roblox "RNA") over ngtcp2 + nghttp3.
//
// The engine hands the host a finished join URL, a receive-ring geometry in
// guest memory and the certificate hashes parsed out of joinScript.  All guest
// reads and writes go through guest.h.
//
// Real backend (WEBLOX_HAVE_NGTCP2 + WEBLOX_HAVE_NGHTTP3 + TLS):
//   * UDP socket + non-blocking connect, QUIC v1 handshake with ALPN "h3"
//   * peer certificate SHA-256 checked against the joinScript pins
//   * HTTP/3 CONNECT stream, h3 stream DATA in both directions, DATAGRAMs,
//     close and the receive ring
// Without the libraries (or without a TLS provider) every entry point keeps
// the original no-op/logging behaviour so CI and the smoke test stay green.
//
// Remaining TODOs are marked WT_TODO below; they are protocol details that do
// not affect transport correctness (see docs/CI.md for the full list).
// On Windows, winsock2.h must precede windows.h (pulled in via WC.h) or the
// legacy winsock.h definitions collide.
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

#include "host.h"
#include "guest.h"
#include "embind.h"
#include "fibers.h"
#include "webtransport.h"
#include "ua.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
#define wt_strcasecmp _stricmp
typedef int wt_ssize;
typedef SOCKET wt_socket;
#define WT_BAD_SOCKET INVALID_SOCKET
#define wt_socket_close(s) closesocket(s)
#define wt_last_error() WSAGetLastError()
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <strings.h>
#include <unistd.h>
#define wt_strcasecmp strcasecmp
typedef ssize_t wt_ssize;
typedef int wt_socket;
#define WT_BAD_SOCKET (-1)
#define wt_socket_close(s) close(s)
#define wt_last_error() errno
#endif

#if defined(WEBLOX_HAVE_SDL3)
#include <SDL3/SDL.h>
#endif

#if defined(WEBLOX_HAVE_NGTCP2)
#include <ngtcp2/ngtcp2.h>
#endif
#if defined(WEBLOX_HAVE_NGTCP2_TLS)
#include <ngtcp2/ngtcp2_crypto.h>
#include <ngtcp2/ngtcp2_crypto_ossl.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#endif
#if defined(WEBLOX_HAVE_NGHTTP3)
#include <nghttp3/nghttp3.h>
#endif

#define WT_CONN_MAX 8
#define WT_STREAM_MAX 32
#define WT_PIN_MAX 8
#define WT_PIN_LEN 65
#define WT_URL_LEN 512
#define WT_HOST_LEN 256
#define WT_PATH_LEN 256
#define WT_PKT_LEN 65536

/* A macro body may not contain `defined` (C11 6.10.1p4, -Wexpansion-to-defined);
 * resolve the combination once here and use a plain 0/1 elsewhere. */
#if defined(WEBLOX_HAVE_NGTCP2) && defined(WEBLOX_HAVE_NGHTTP3) &&              \
    defined(WEBLOX_HAVE_NGTCP2_TLS)
#define WT_BACKEND_READY 1
#else
#define WT_BACKEND_READY 0
#endif

#if defined(WEBLOX_HAVE_NGHTTP3)
typedef struct wt_write {
  struct wt_write* next;
  unsigned char* data;
  size_t len, off;
  int64_t stream_id;
  int fin;
} wt_write;

/* Bytes the host writes on a stream of its own (the HTTP/3 control stream).
 * nghttp3 1.19 has no API for draft-02 settings, so the control stream is
 * not bound to nghttp3 and the SETTINGS frame is written here. */
typedef struct wt_raw {
  struct wt_raw* next;
  unsigned char* data;
  size_t len, off;
  int64_t stream_id;
  int fin;
} wt_raw;
#endif

typedef struct {
  int used;
  u32 id;
  char url[WT_URL_LEN];
  char host[WT_HOST_LEN];
  char path[WT_PATH_LEN];
  unsigned short port;
  char pins[WT_PIN_MAX][WT_PIN_LEN];
  u32 npins;
  u32 ring_data, ring_head, ring_tail, ring_slot, ring_nslots;
  u32 dropped;
  int64_t streams[WT_STREAM_MAX]; /* bidi stream ids, 0 means free */
  int paused[WT_STREAM_MAX];
  /* Engine-opened WebTransport streams: guest stream id -> QUIC uni
   * stream id.  Chrome opens one uni stream per engine stream, and every
   * one starts with the draft-02 header `40 54 00` (type 0x54, session 0;
   * measured 2026-12-04 from Chrome's own WebTransport). */
  int64_t guest_sid[WT_STREAM_MAX];
  int64_t quic_sid[WT_STREAM_MAX];
  int nstreams;
  /* Server-initiated uni streams: the WebTransport header is stripped from
   * the bytes the engine sees, and the QUIC stream id becomes its stream
   * id.  state 0 buffers the header, 2 is a WebTransport stream, 3 is an
   * HTTP/3 stream that nghttp3 owns. */
  int64_t in_sids[WT_STREAM_MAX];
  unsigned char in_state[WT_STREAM_MAX];
  int in_len[WT_STREAM_MAX];
  unsigned char in_buf[WT_STREAM_MAX][16];

  wt_socket sock;
  int sock_connected;
  int handshake_done;
  int connect_opened;
  int connect_sent;
  int connect_status; /* HTTP/3 :status of the CONNECT response, -1 if absent */
  char draft[16];     /* sec-webtransport-http3-draft response, empty if absent */
  unsigned char pkt[WT_PKT_LEN];
  struct sockaddr_storage local;
  socklen_t local_len;
  struct sockaddr_storage remote;
  socklen_t remote_len;

#if defined(WEBLOX_HAVE_NGTCP2)
  ngtcp2_conn* qc;
  ngtcp2_path qpath;
#endif
#if defined(WEBLOX_HAVE_NGTCP2_TLS)
  SSL_CTX* ssl_ctx;
  SSL* ssl;
  ngtcp2_crypto_ossl_ctx* ossl_ctx;
  ngtcp2_crypto_conn_ref conn_ref;
#endif
#if defined(WEBLOX_HAVE_NGHTTP3)
  nghttp3_conn* h3;
  int64_t connect_stream;
  wt_write* pending;
  wt_write* pending_tail;
  wt_write* sending;
  wt_raw* raw;
  wt_raw* raw_tail;
#endif
} wt_conn;

static wt_conn g_conns[WT_CONN_MAX];
static wt_signal_fn g_signal;
static w2c_WebClient* g_wt_signal_inst;
static int g_initialized;
static int g_sockets_ready;

static wt_conn* conn_get(u32 id) {
  for (int i = 0; i < WT_CONN_MAX; ++i)
    if (g_conns[i].used && g_conns[i].id == id) return &g_conns[i];
  return NULL;
}

static void wt_log_once(const char* what) {
  static char seen[128][96];
  static unsigned n;
  for (unsigned i = 0; i < n; ++i)
    if (!strcmp(seen[i], what)) return;
  if (n < 128) {
    snprintf(seen[n], sizeof seen[n], "%s", what);
    ++n;
  }
  fprintf(stderr, "[wt] %s not implemented\n", what);
}

// The engine exposes these callbacks through its embind registry
// (`rbx_wasm_rna_on_*`); WebClient.js reaches them as `Module[name]`.  Call
// them synchronously with the engine's i32 arguments.  Without this the host
// logged every event and never told the guest, so a connected WebTransport
// stayed idle and the DataModel never arrived.
static void wt_signal_embind(w2c_WebClient* inst, const char* name,
                             const u32* args, u32 argc) {
  if (!inst) return;
  switch (argc) {
    case 1:
      weblox_embind_call(inst, name, weblox_arg_i32((int32_t)args[0]),
                         WEBLOX_ARG_END);
      break;
    case 2:
      weblox_embind_call(inst, name, weblox_arg_i32((int32_t)args[0]),
                         weblox_arg_i32((int32_t)args[1]), WEBLOX_ARG_END);
      break;
    case 3:
      weblox_embind_call(inst, name, weblox_arg_i32((int32_t)args[0]),
                         weblox_arg_i32((int32_t)args[1]),
                         weblox_arg_i32((int32_t)args[2]), WEBLOX_ARG_END);
      break;
    case 5:
      weblox_embind_call(inst, name, weblox_arg_i32((int32_t)args[0]),
                         weblox_arg_i32((int32_t)args[1]),
                         weblox_arg_i32((int32_t)args[2]),
                         weblox_arg_i32((int32_t)args[3]),
                         weblox_arg_i32((int32_t)args[4]), WEBLOX_ARG_END);
      break;
    default:
      fprintf(stderr, "[wt] no embind marshalling for %s argc=%u\n", name, argc);
      break;
  }
}

static void wt_signal(const char* name, const u32* args, u32 argc) {
  if (g_signal) {
    g_signal(name, args, argc);
    return;
  }
  // The engine reaches these through `Module[name]` on the thread that
  // created the transport; call the embind binding synchronously there.
  w2c_WebClient* inst = weblox_fiber_instance();
  wt_signal_embind(inst ? inst : g_wt_signal_inst, name, args, argc);
}

static int64_t wt_now_ns(void) {
#if defined(WEBLOX_HAVE_SDL3)
  return (int64_t)SDL_GetTicksNS();
#else
  return (int64_t)clock() * 1000000000LL / CLOCKS_PER_SEC;
#endif
}

static int64_t wt_now_us(void) { return wt_now_ns() / 1000; }

/* ------------------------------------------------------------------------- */
/* Packet capture                                                            */
/* ------------------------------------------------------------------------- */

/* `WC_WT_PCAP=<path>` records every QUIC datagram as a raw IPv4/UDP packet in
 * a pcap file, so `tshark -r <path> -V` shows the Initial's QUIC version,
 * DCID, token and the server's answer (or the absence of one).  A UDP socket
 * has no link layer, so the Ethernet header is left out (LINKTYPE_RAW) and the
 * IPv4/UDP headers are synthesised from the connected socket. */
static struct {
  FILE* fp;
  u32 id;
} g_pcap;

static u16 wt_csum16(const unsigned char* p, size_t n) {
  u32 sum = 0;
  for (size_t i = 0; i + 1 < n; i += 2) sum += (u32)((p[i] << 8) | p[i + 1]);
  if (n & 1) sum += (u32)p[n - 1] << 8;
  while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
  return (u16)~sum;
}

static void wt_pcap_addr(const struct sockaddr_storage* ss, unsigned char ip[4],
                         u16* port) {
  ip[0] = ip[1] = ip[2] = ip[3] = 0;
  *port = 0;
  if (!ss || ss->ss_family != AF_INET) return;
  const struct sockaddr_in* in = (const struct sockaddr_in*)ss;
  memcpy(ip, &in->sin_addr, 4);
  *port = ntohs(in->sin_port);
}

static void wt_pcap_write(int outgoing, const wt_conn* c,
                          const unsigned char* buf, size_t len) {
  static unsigned char frame[WT_PKT_LEN + 28];
  if (!g_pcap.fp || !len || len > 0xffff - 28) return;
  unsigned char src_ip[4], dst_ip[4];
  u16 src_port, dst_port;
  wt_pcap_addr(outgoing ? &c->local : &c->remote, src_ip, &src_port);
  wt_pcap_addr(outgoing ? &c->remote : &c->local, dst_ip, &dst_port);
  unsigned char* ip = frame;
  memset(ip, 0, 20);
  ip[0] = 0x45;
  const u16 total = (u16)(28 + len);
  ip[2] = (unsigned char)(total >> 8);
  ip[3] = (unsigned char)total;
  ip[4] = (unsigned char)(g_pcap.id >> 8);
  ip[5] = (unsigned char)g_pcap.id;
  ++g_pcap.id;
  ip[6] = 0x40;
  ip[8] = 64;
  ip[9] = 17;
  memcpy(ip + 12, src_ip, 4);
  memcpy(ip + 16, dst_ip, 4);
  const u16 ip_csum = wt_csum16(ip, 20);
  ip[10] = (unsigned char)(ip_csum >> 8);
  ip[11] = (unsigned char)ip_csum;
  unsigned char* udp = frame + 20;
  udp[0] = (unsigned char)(src_port >> 8);
  udp[1] = (unsigned char)src_port;
  udp[2] = (unsigned char)(dst_port >> 8);
  udp[3] = (unsigned char)dst_port;
  const u16 udp_len = (u16)(8 + len);
  udp[4] = (unsigned char)(udp_len >> 8);
  udp[5] = (unsigned char)udp_len;
  udp[6] = udp[7] = 0;
  memcpy(frame + 28, buf, len);
  const long long us = (long long)wt_now_us();
  u32 rec[4];
  rec[0] = (u32)(us / 1000000);
  rec[1] = (u32)(us % 1000000);
  rec[2] = (u32)(28 + len);
  rec[3] = (u32)(28 + len);
  fwrite(rec, sizeof rec, 1, g_pcap.fp);
  fwrite(frame, 28 + len, 1, g_pcap.fp);
}

static void wt_pcap_open(void) {
  if (g_pcap.fp) return;
  const char* path = getenv("WC_WT_PCAP");
  if (!path || !*path) return;
  FILE* fp = fopen(path, "wb");
  if (!fp) {
    fprintf(stderr, "[wt] pcap: cannot open %s\n", path);
    return;
  }
  static const unsigned char global[24] = {
      0xd4, 0xc3, 0xb2, 0xa1, /* magic (little endian) */
      0x02, 0x00, 0x04, 0x00, /* version 2.4 */
      0, 0, 0, 0,             /* thiszone */
      0, 0, 0, 0,             /* sigfigs */
      0xff, 0xff, 0, 0,       /* snaplen 65535 */
      0x65, 0, 0, 0           /* LINKTYPE_RAW (101) */
  };
  fwrite(global, sizeof global, 1, fp);
  setvbuf(fp, NULL, _IONBF, 0);
  g_pcap.fp = fp;
  g_pcap.id = 0;
  fprintf(stderr, "[wt] pcap %s\n", path);
}

static void wt_signal_connect_error(wt_conn* c, int code) {
  u32 args[2] = {c->id, (u32)code};
  wt_signal("rbx_wasm_rna_on_connect_error", args, 2);
}

static void wt_signal_connect_success(wt_conn* c) {
  // WebClient.js calls `rbx_wasm_rna_on_connect_success(id, maxDatagramSize)`.
  // The second argument was missing, so the engine saw an undefined MTU.
  u32 args[2] = {c->id, 1200};
  fprintf(stderr, "[wt] signal connect_success id=%u mtu=%u\n", c->id, 1200u);
  wt_signal("rbx_wasm_rna_on_connect_success", args, 2);
}

/* ------------------------------------------------------------------------- */
/* Guest receive ring                                                        */
/* ------------------------------------------------------------------------- */

static void ring_put(wt_conn* c, u32 kind, u32 sid, const unsigned char* buf, u32 len) {
  if (!c->ring_slot || !c->ring_nslots) return;
  unsigned char* hp = guest_ptr(c->ring_head, 4);
  unsigned char* tp = guest_ptr(c->ring_tail, 4);
  if (!hp || !tp) return;
  u32 head_bytes, tail_bytes;
  memcpy(&head_bytes, hp, 4);
  memcpy(&tail_bytes, tp, 4);
  u64 head = head_bytes, tail = tail_bytes;
  /* ring_nslots must be a power of two for the index mask below. */
  if (head - tail >= c->ring_nslots) {
    ++c->dropped;
    return;
  }
  u32 n = len > c->ring_slot ? c->ring_slot : len;
  u32 idx = (u32)(head & (c->ring_nslots - 1));
  unsigned char* dst = guest_ptr(c->ring_data + (u64)idx * c->ring_slot, n);
  if (!dst) return;
  memcpy(dst, buf, n);
  guest_put_u32(c->ring_head, head_bytes + 1);
  u32 args[5] = {c->id, kind, sid, idx, n};
  wt_signal("rbx_wasm_rna_on_receive_ring_slot", args, 5);
}

/* ------------------------------------------------------------------------- */
/* Certificate pins from joinScript                                          */
/* ------------------------------------------------------------------------- */

// WebClient.js hands the pins to `new WebTransport` as
// `Uint8Array.from(atob(pin))`, i.e. each pin is *base64* of the 32-byte
// SHA-256 digest.  This host used to compare the digest's hex string, so every
// pinned join failed with ERR_CRYPTO before a single stream opened (measured
// 2026-12-04, the game DataModel never arrived).  Accept base64 (the browser
// form) and hex (handy for debugging) — both are public certificate hashes.
static void wt_base64(const unsigned char* in, size_t n, char* out) {
  static const char table[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t o = 0;
  for (size_t i = 0; i < n; i += 3) {
    const unsigned v = (unsigned)in[i] << 16 |
                       (i + 1 < n ? (unsigned)in[i + 1] << 8 : 0u) |
                       (i + 2 < n ? (unsigned)in[i + 2] : 0u);
    out[o++] = table[(v >> 18) & 63];
    out[o++] = table[(v >> 12) & 63];
    out[o++] = i + 1 < n ? table[(v >> 6) & 63] : '=';
    out[o++] = i + 2 < n ? table[v & 63] : '=';
  }
  out[o] = '\0';
}

bool wt_pin_matches(u32 connection_id, const unsigned char* md, size_t len) {
  wt_conn* c = conn_get(connection_id);
  if (!c || !md || len != 32) return false;
  /* No pins were supplied: the browser path accepts the platform trust store. */
  if (!c->npins) return true;
  char hex[65];
  static const char digits[] = "0123456789abcdef";
  for (size_t i = 0; i < len; ++i) {
    hex[i * 2] = digits[md[i] >> 4];
    hex[i * 2 + 1] = digits[md[i] & 15];
  }
  hex[len * 2] = '\0';
  char b64[64];
  wt_base64(md, len, b64);
  for (u32 i = 0; i < c->npins; ++i)
    if (!wt_strcasecmp(c->pins[i], hex) || !strcmp(c->pins[i], b64)) return true;
  fprintf(stderr, "[wt] certificate pin mismatch on connection %u\n", connection_id);
  return false;
}

/* ------------------------------------------------------------------------- */
/* Backend helpers                                                           */
/* ------------------------------------------------------------------------- */

#if defined(WEBLOX_HAVE_NGTCP2_TLS)
/* Log the TLS bytes ngtcp2 hands to the handshaker: a server Initial that
 * carries no CRYPTO frame (or one this client cannot decrypt) never reaches
 * this callback, which distinguishes "server ignored us" from "TLS failed". */
static int wt_recv_crypto_data(ngtcp2_conn* conn, ngtcp2_encryption_level level,
                               uint64_t offset, const uint8_t* data,
                               size_t datalen, void* user_data) {
  wt_conn* c = (wt_conn*)user_data;
  fprintf(stderr, "[wt] crypto conn=%u level=%d offset=%llu len=%zu\n",
          c ? c->id : 0, (int)level, (unsigned long long)offset, datalen);
  return ngtcp2_crypto_recv_crypto_data_cb(conn, level, offset, data, datalen,
                                           user_data);
}

static ngtcp2_conn* conn_ref_get(ngtcp2_crypto_conn_ref* ref) {
  wt_conn* c = (wt_conn*)ref->user_data;
  return c ? c->qc : NULL;
}

/* Log every TLS handshake message the handshaker sends or receives.  This is
 * what tells "the server answered with an ACK only" apart from "TLS produced
 * no ClientHello" or "a ServerHello/alert arrived but was dropped". */
static void wt_tls_msg(int write_p, int version, int content_type,
                       const void* buf, size_t len, SSL* ssl, void* arg) {
  (void)version;
  (void)buf;
  (void)ssl;
  (void)arg;
  fprintf(stderr, "[tls] %s content=%d len=%zu\n", write_p ? "out" : "in",
          content_type, len);
}

static int wt_verify_cert(int preverify_ok, X509_STORE_CTX* ctx) {
  SSL* ssl = (SSL*)X509_STORE_CTX_get_ex_data(
      ctx, SSL_get_ex_data_X509_STORE_CTX_idx());
  if (!ssl) return preverify_ok;
  ngtcp2_crypto_conn_ref* ref = (ngtcp2_crypto_conn_ref*)SSL_get_app_data(ssl);
  wt_conn* c = ref ? (wt_conn*)ref->user_data : NULL;
  X509* cert = X509_STORE_CTX_get_current_cert(ctx);
  if (!c || !cert) return preverify_ok;
  unsigned char md[EVP_MAX_MD_SIZE];
  unsigned int mdlen = 0;
  if (X509_digest(cert, EVP_sha256(), md, &mdlen) != 1 || mdlen != 32)
    return 0;
  if (!wt_pin_matches(c->id, md, mdlen)) return 0;
  /* joinScript pins are authoritative, like the browser certificate pinning
   * path; a matching pin accepts the peer even without a system trust store. */
  return 1;
}

static void wt_rand(uint8_t* dest, size_t len, const ngtcp2_rand_ctx* ctx) {
  (void)ctx;
  if (RAND_bytes(dest, (int)len) != 1) {
    fprintf(stderr, "[wt] RAND_bytes failed\n");
    memset(dest, 0x5a, len);
  }
}

static int wt_new_cid(ngtcp2_conn* conn, ngtcp2_cid* cid,
                      ngtcp2_stateless_reset_token* token, size_t cidlen,
                      void* user_data) {
  (void)conn; (void)user_data;
  if (RAND_bytes(cid->data, (int)cidlen) != 1 ||
      RAND_bytes(token->data, sizeof token->data) != 1)
    return NGTCP2_ERR_CALLBACK_FAILURE;
  cid->datalen = cidlen;
  return 0;
}

static int wt_handshake_completed(ngtcp2_conn* conn, void* user_data) {
  wt_conn* c = (wt_conn*)user_data;
  (void)conn;
  c->handshake_done = 1;
  fprintf(stderr, "[wt] handshake completed conn=%u\n", c ? c->id : 0);
  /* Wait for the h3 CONNECT response before reporting success. */
  return 0;
}

#if defined(WEBLOX_HAVE_NGHTTP3)
/* QUIC varint, as RFC 9000 section 16 defines it.  Returns 0 when the
 * buffer holds only part of the value. */
static int wt_parse_varint(const unsigned char* b, size_t len, size_t* pos,
                           u64* out) {
  if (*pos >= len) return 0;
  size_t n = (size_t)1 << (b[*pos] >> 6);
  if (*pos + n > len) return 0;
  u64 v = 0;
  for (size_t i = 0; i < n; ++i) v = (v << 8) | b[*pos + i];
  if (n > 1) v &= (1ULL << (8 * n - 2)) - 1;
  *out = v;
  *pos += n;
  return 1;
}

static void wt_h3_feed(wt_conn* c, ngtcp2_conn* conn, int64_t sid,
                       const uint8_t* data, size_t len, int fin) {
  nghttp3_ssize consumed = nghttp3_conn_read_stream2(c->h3, sid, data, len,
                                                     fin, wt_now_ns());
  if (consumed < 0) {
    fprintf(stderr, "[wt] h3 read: %s\n", nghttp3_strerror((int)consumed));
    return;
  }
  ngtcp2_conn_extend_max_stream_offset(conn, sid, (uint64_t)consumed);
  ngtcp2_conn_extend_max_offset(conn, (uint64_t)consumed);
}

/* Route a server-initiated unidirectional stream.  draft-02 section 4.3:
 * a WebTransport stream starts with the stream type 0x54 and the session
 * id, and the engine must see only the bytes after that header.  Returns 1
 * when this function owns (and delivered) the data. */
static int wt_stream_route(wt_conn* c, ngtcp2_conn* conn, int64_t sid,
                           const uint8_t* data, size_t len, int fin) {
  if ((sid & 3) != 2) return 0; /* server-initiated uni streams only */
  int slot = -1;
  for (int i = 0; i < WT_STREAM_MAX; ++i)
    if (c->in_sids[i] == sid) { slot = i; break; }
  if (slot < 0) {
    for (int i = 0; i < WT_STREAM_MAX; ++i)
      if (!c->in_sids[i]) { slot = i; break; }
    if (slot < 0) return 0;
    c->in_sids[slot] = sid;
    c->in_state[slot] = 0;
    c->in_len[slot] = 0;
  }
  if (c->in_state[slot] == 2) {
    if (len) ring_put(c, 1, (u32)(uint64_t)sid, data, (u32)len);
    return 1;
  }
  if (c->in_state[slot] == 3) {
    wt_h3_feed(c, conn, sid, data, len, fin);
    return 1;
  }
  size_t pos = 0;
  u64 type = 0, session = 0;
  if (c->in_len[slot] == 0) {
    if (!wt_parse_varint(data, len, &pos, &type) ||
        !wt_parse_varint(data, len, &pos, &session)) {
      if (len > sizeof c->in_buf[slot]) return 0;
      memcpy(c->in_buf[slot], data, len);
      c->in_len[slot] = (int)len;
      return 1;
    }
    if (type == 0x54) {
      c->in_state[slot] = 2;
      if (len > pos)
        ring_put(c, 1, (u32)(uint64_t)sid, data + pos, (u32)(len - pos));
    } else {
      c->in_state[slot] = 3;
      wt_h3_feed(c, conn, sid, data, len, fin);
    }
    return 1;
  }
  size_t n = (size_t)c->in_len[slot];
  if (n + len > sizeof c->in_buf[slot]) {
    c->in_state[slot] = 3;
    wt_h3_feed(c, conn, sid, c->in_buf[slot], n, 0);
    wt_h3_feed(c, conn, sid, data, len, fin);
    c->in_len[slot] = 0;
    return 1;
  }
  memcpy(c->in_buf[slot] + n, data, len);
  n += len;
  c->in_len[slot] = (int)n;
  pos = 0;
  if (!wt_parse_varint(c->in_buf[slot], n, &pos, &type) ||
      !wt_parse_varint(c->in_buf[slot], n, &pos, &session))
    return 1;
  if (type == 0x54) {
    c->in_state[slot] = 2;
    if (n > pos)
      ring_put(c, 1, (u32)(uint64_t)sid, c->in_buf[slot] + pos,
               (u32)(n - pos));
  } else {
    c->in_state[slot] = 3;
    wt_h3_feed(c, conn, sid, c->in_buf[slot], n, fin);
  }
  c->in_len[slot] = 0;
  return 1;
}
#endif /* WEBLOX_HAVE_NGHTTP3 */

static int wt_recv_stream_data(ngtcp2_conn* conn, uint32_t flags,
                               int64_t stream_id, uint64_t offset,
                               const uint8_t* data, size_t datalen,
                               void* user_data, void* stream_user_data) {
  (void)conn; (void)offset; (void)stream_user_data;
  wt_conn* c = (wt_conn*)user_data;
#if defined(WEBLOX_HAVE_NGHTTP3)
  if (c->h3) {
    if (wt_stream_route(c, conn, stream_id, data, datalen,
                        (flags & NGTCP2_STREAM_DATA_FLAG_FIN) != 0))
      return 0;
    nghttp3_ssize consumed = nghttp3_conn_read_stream2(
        c->h3, stream_id, data, datalen,
        (flags & NGTCP2_STREAM_DATA_FLAG_FIN) != 0, wt_now_ns());
    if (consumed < 0) {
      fprintf(stderr, "[wt] h3 read: %s\n", nghttp3_strerror((int)consumed));
      return NGTCP2_ERR_CALLBACK_FAILURE;
    }
    ngtcp2_conn_extend_max_stream_offset(conn, stream_id, (uint64_t)consumed);
    ngtcp2_conn_extend_max_offset(conn, (uint64_t)consumed);
  }
#else
  (void)flags; (void)stream_id; (void)data; (void)datalen;
#endif
  return 0;
}

static int wt_recv_datagram(ngtcp2_conn* conn, uint32_t flags,
                            const uint8_t* data, size_t datalen,
                            void* user_data) {
  (void)conn; (void)flags;
  wt_conn* c = (wt_conn*)user_data;
  fprintf(stderr, "[wt] datagram in %zu B\n", datalen);
  if (datalen > 0) ring_put(c, 2 /* datagram */, 0, data, (u32)datalen);
  return 0;
}

/* DATAGRAM fate is per-frame: ngtcp2 reports the id handed to
 * ngtcp2_conn_writev_datagram once the packet carrying it is acknowledged, or
 * once it is declared lost.  That id is the guest's (hi, lo) pair, so the
 * signal can be rebuilt without a bookkeeping table. */
static int wt_ack_datagram(ngtcp2_conn* conn, uint64_t dgram_id,
                           void* user_data) {
  (void)conn;
  wt_conn* c = (wt_conn*)user_data;
  if (c) {
    u32 args[3] = {c->id, (u32)(dgram_id >> 32), (u32)dgram_id};
    wt_signal("rbx_wasm_rna_on_datagram_acked", args, 3);
  }
  return 0;
}

static int wt_lost_datagram(ngtcp2_conn* conn, uint64_t dgram_id,
                            void* user_data) {
  (void)conn;
  wt_conn* c = (wt_conn*)user_data;
  if (c) {
    u32 args[3] = {c->id, (u32)(dgram_id >> 32), (u32)dgram_id};
    wt_signal("rbx_wasm_rna_on_datagram_lost", args, 3);
  }
  return 0;
}

static int wt_acked_stream_data(ngtcp2_conn* conn, int64_t stream_id,
                                uint64_t offset, uint64_t datalen,
                                void* user_data, void* stream_user_data) {
  (void)conn; (void)offset; (void)stream_user_data;
  wt_conn* c = (wt_conn*)user_data;
#if defined(WEBLOX_HAVE_NGHTTP3)
  if (c->h3) nghttp3_conn_add_ack_offset(c->h3, stream_id, datalen);
#else
  (void)stream_id; (void)datalen;
#endif
  return 0;
}
#endif /* WEBLOX_HAVE_NGTCP2_TLS */

#if defined(WEBLOX_HAVE_NGHTTP3) && defined(WEBLOX_HAVE_NGTCP2)
static int wt_h3_recv_data(nghttp3_conn* h3, int64_t stream_id,
                           const uint8_t* data, size_t datalen,
                           void* conn_user_data, void* stream_user_data) {
  (void)h3; (void)stream_user_data;
  wt_conn* c = (wt_conn*)conn_user_data;
  fprintf(stderr, "[h3] data stream=%lld len=%zu\n", (long long)stream_id,
          datalen);
  ring_put(c, 1 /* stream data */, (u32)(uint64_t)stream_id, data, (u32)datalen);
  return 0;
}

/* Capture the CONNECT response status.  Matched by header name rather than the
 * nghttp3 token enum so this builds against every nghttp3 with recv_header. */
static int wt_h3_recv_header(nghttp3_conn* h3, int64_t stream_id,
                             int32_t token, nghttp3_rcbuf* name,
                             nghttp3_rcbuf* value, uint8_t flags,
                             void* conn_user_data, void* stream_user_data) {
  (void)h3; (void)token; (void)flags; (void)stream_user_data;
  wt_conn* c = (wt_conn*)conn_user_data;
  if (!c) return 0;
  nghttp3_vec n = nghttp3_rcbuf_get_buf(name);
  nghttp3_vec v = nghttp3_rcbuf_get_buf(value);
  fprintf(stderr, "[h3] hdr stream=%lld %.*s: %.*s\n", (long long)stream_id,
          (int)n.len, (const char*)n.base, (int)v.len, (const char*)v.base);
  if (stream_id != c->connect_stream) return 0;
  if (n.len == 7 && memcmp(n.base, ":status", 7) == 0) {
    int status = 0;
    for (size_t i = 0; i < v.len; ++i) {
      if (v.base[i] < '0' || v.base[i] > '9') { status = -1; break; }
      status = status * 10 + (v.base[i] - '0');
      if (status > 999) { status = -1; break; }
    }
    c->connect_status = (v.len && status > 99) ? status : -1;
    return 0;
  }
  /* draft-02 section 6: the server selects the version with this header. */
  if (n.len == 28 && memcmp(n.base, "sec-webtransport-http3-draft", 28) == 0) {
    size_t k = v.len < sizeof c->draft - 1 ? v.len : sizeof c->draft - 1;
    memcpy(c->draft, v.base, k);
    c->draft[k] = '\0';
  }
  return 0;
}

static int wt_h3_end_headers(nghttp3_conn* h3, int64_t stream_id, int fin,
                             void* conn_user_data, void* stream_user_data) {
  (void)h3; (void)fin; (void)stream_user_data;
  wt_conn* c = (wt_conn*)conn_user_data;
  fprintf(stderr, "[h3] end_headers stream=%lld status=%d\n",
          (long long)stream_id, c ? c->connect_status : -2);
  if (!c || stream_id != c->connect_stream || c->connect_sent) return 0;
  c->connect_sent = 1;
  /* The WebTransport spec requires a 2xx CONNECT response; a 3xx/4xx/5xx means
   * the server refused the session (bad path, expired token, unsupported
   * draft) and the engine must learn that instead of half-connecting. */
  if (c->connect_status < 200 || c->connect_status > 299) {
    fprintf(stderr, "[wt] CONNECT rejected: HTTP status %d\n",
            c->connect_status);
    wt_signal_connect_error(c, -4);
    return 0;
  }
  fprintf(stderr, "[wt] CONNECT accepted: status=%d draft=%s\n",
          c->connect_status, c->draft[0] ? c->draft : "(none)");
  wt_signal_connect_success(c);
  return 0;
}

static int wt_h3_stream_close(nghttp3_conn* h3, int64_t stream_id,
                              uint64_t app_error_code, void* conn_user_data,
                              void* stream_user_data) {
  (void)h3; (void)app_error_code; (void)stream_user_data;
  wt_conn* c = (wt_conn*)conn_user_data;
  if (!c) return 0;
  for (int i = 0; i < WT_STREAM_MAX; ++i)
    if (c->streams[i] == stream_id) { c->streams[i] = 0; break; }
  return 0;
}

static nghttp3_nv wt_nv(const char* name, const char* value) {
  nghttp3_nv nv;
  nv.name = (const uint8_t*)name;
  nv.value = (const uint8_t*)value;
  nv.namelen = strlen(name);
  nv.valuelen = strlen(value);
  nv.flags = NGHTTP3_NV_FLAG_NONE;
  return nv;
}

static int wt_h3_recv_settings2(nghttp3_conn* h3,
                                const nghttp3_proto_settings* settings,
                                void* conn_user_data) {
  (void)h3; (void)settings; (void)conn_user_data;
  return 0;
}
static void wt_h3_rand(uint8_t* dest, size_t len) {
#if defined(WEBLOX_HAVE_NGTCP2_TLS)
  if (RAND_bytes(dest, (int)len) != 1) memset(dest, 0x5a, len);
#else
  static uint32_t seed = 0x9e3779b9u;
  for (size_t i = 0; i < len; ++i) {
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    dest[i] = (uint8_t)seed;
  }
#endif
}

static nghttp3_ssize wt_h3_read_data(nghttp3_conn* h3, int64_t stream_id,
                                     nghttp3_vec* vec, size_t veccnt,
                                     uint32_t* pflags, void* user_data,
                                     void* stream_user_data) {
  (void)h3; (void)veccnt; (void)stream_user_data;
  wt_conn* c = (wt_conn*)user_data;
  if (!c || veccnt == 0) return NGHTTP3_ERR_WOULDBLOCK;
  /* Serve only writes belonging to this stream.  WOULDBLOCK keeps a WebTransport
   * CONNECT stream open with no data to send, which is the normal state. */
  wt_write** link = &c->pending;
  while (*link && (*link)->stream_id != stream_id) link = &(*link)->next;
  wt_write* w = *link;
  if (!w) return NGHTTP3_ERR_WOULDBLOCK;
  *link = w->next;
  if (!c->pending) c->pending_tail = NULL;
  c->sending = w;
  vec[0].base = w->data ? w->data + w->off : NULL;
  vec[0].len = w->len - w->off;
  if (w->fin) *pflags |= NGHTTP3_DATA_FLAG_EOF;
  return 1;
}

static void wt_write_free(wt_conn* c, wt_write* w) {
  (void)c;
  if (!w) return;
  free(w->data);
  free(w);
}

static void wt_flush_pending(wt_conn* c);
static FILE* g_keylog_fp;
static void wt_keylog_cb(const SSL* ssl, const char* line) {
  (void)ssl;
  if (!g_keylog_fp) {
    const char* path = getenv("WC_WT_KEYLOG");
    if (!path || !*path) return;
    g_keylog_fp = fopen(path, "w");
    if (!g_keylog_fp) return;
  }
  fprintf(g_keylog_fp, "%s\n", line);
  fflush(g_keylog_fp);
}
static void wt_raw_push(wt_conn* c, int64_t stream_id,
                        const unsigned char* data, size_t len, int fin);
static void wt_flush_raw(wt_conn* c);

static int wt_open_h3_connect(wt_conn* c) {
  fprintf(stderr, "[wt] opening h3 CONNECT on %s%s\n", c->host, c->path);
  /* A client opens one control stream and two QPACK streams, and nghttp3
   * must know all three before a request is submitted: submit_request
   * asserts conn->tx.qenc (measured 2026-12-04: SIGABRT in
   * nghttp3_conn_submit_request because QPACK was bound after the
   * request). */
  int64_t control = -1, qenc = -1, qdec = -1;
  if (ngtcp2_conn_open_uni_stream(c->qc, &control, NULL) != 0 ||
      ngtcp2_conn_open_uni_stream(c->qc, &qenc, NULL) != 0 ||
      ngtcp2_conn_open_uni_stream(c->qc, &qdec, NULL) != 0) {
    fprintf(stderr, "[wt] cannot open h3 control/QPACK streams\n");
    return -1;
  }
  /* Keep the control stream for the host: draft-02 needs
   * SETTINGS_ENABLE_WEBTRANSPORT (0x2b603742) and nghttp3 1.19 has no
   * API for it.  Without it the server answered the whole QUIC/TLS
   * handshake and kept the connection alive, but never replied to the
   * CONNECT (measured 2026-12-04).  This is the SETTINGS list the Deno
   * host sent, and that joined. */
  static const unsigned char settings[] = {
      0x00,                                 /* stream type: control */
      0x04, 0x1c,                           /* SETTINGS frame, 28 bytes */
      0x08, 0x01,                           /* ENABLE_CONNECT_PROTOCOL */
      0x33, 0x01,                           /* H3_DATAGRAM */
      0x80, 0xff, 0xd2, 0x77, 0x01,         /* greased */
      0xc0, 0x00, 0x00, 0x00, 0xc6, 0x71, 0x70, 0x6a, 0x01, /* greased */
      0xab, 0x60, 0x37, 0x43, 0x01,         /* WT_MAX_SESSIONS */
      0xab, 0x60, 0x37, 0x42, 0x01,         /* ENABLE_WEBTRANSPORT */
  };
  wt_raw_push(c, control, settings, sizeof settings, 0);
  /* SETTINGS must reach the peer before the request: flushing on the
   * next pump let the CONNECT HEADERS go first (measured 2026-12-04). */
  wt_flush_raw(c);

  int rv = nghttp3_conn_bind_qpack_streams(c->h3, qenc, qdec);
  if (rv != 0) {
    fprintf(stderr, "[wt] h3 qpack bind: %s\n", nghttp3_strerror(rv));
    return -1;
  }

  int64_t sid = -1;
  if (ngtcp2_conn_open_bidi_stream(c->qc, &sid, NULL) != 0) return -1;
  if (sid < 0 || sid >= (int64_t)WT_STREAM_MAX * 4) return -1;
  /* Stream 0 is the client's first bidi stream, so it is a valid id and
   * cannot double as "not opened" (measured 2026-12-04: every pump opened
   * three more control/QPACK streams and the CONNECT was sent repeatedly). */
  c->connect_opened = 1;
  c->connect_stream = sid;
  for (int i = 0; i < WT_STREAM_MAX; ++i)
    if (!c->streams[i]) { c->streams[i] = sid; break; }

  /* Chrome sends `:authority` as GetHostAndOptionalPort(url_), so a
   * non-default port is part of it, and the origin carries it too. */
  char authority[WT_HOST_LEN + 16];
  if (c->port == 443)
    snprintf(authority, sizeof authority, "%s", c->host);
  else
    snprintf(authority, sizeof authority, "%s:%u", c->host, c->port);
  char origin[WT_HOST_LEN + 24];
  snprintf(origin, sizeof origin, "https://%s", authority);
  /* Measured against Roblox/qdmux: extended CONNECT on path
   * `/wt?X-Rbx-Capabilities=<caps>` with `:protocol webtransport` and
   * origin/UA is accepted (`:status 200`); `/wt?cap=` is rejected with 400.
   * Chrome's draft-02 client (QUICHE) sends the request header
   * `sec-webtransport-http3-draft02: 1`; the response header is
   * `sec-webtransport-http3-draft: draft02`.  qdmux does not enforce either:
   * draft-02-only, draft-07-only and no WebTransport SETTINGS all returned
   * 200 in the 2026-12-02 probe.  Use Chrome's shape anyway. */
  nghttp3_nv nva[8];
  size_t nnva = 0;
  nva[nnva++] = wt_nv(":method", "CONNECT");
  nva[nnva++] = wt_nv(":scheme", "https");
  nva[nnva++] = wt_nv(":authority", authority);
  nva[nnva++] = wt_nv(":path", c->path);
  nva[nnva++] = wt_nv(":protocol", "webtransport");
  nva[nnva++] = wt_nv("sec-webtransport-http3-draft02", "1");
  /* `WC_WT_ORIGIN` / `WC_WT_UA` override or drop these headers, so the
   * request shape can be compared against the Deno host's (no origin,
   * no user-agent) when the server stays silent. */
  /* The browser's CONNECT (measured 2026-12-04 from Chrome's own
   * WebTransport) carries `origin: https://play.roblox.com`, the page's
   * origin, not the game server's.  `WC_WT_ORIGIN` still overrides it. */
  const char* origin_env = getenv("WC_WT_ORIGIN");
  const char* origin_value = origin_env ? origin_env : "https://play.roblox.com";
  if (strcmp(origin_value, "none") != 0)
    nva[nnva++] = wt_nv("origin", origin_value);
  /* Chrome's WebTransport CONNECT sends no user-agent (measured
   * 2026-12-04); `WC_WT_UA=<value>` adds one when comparing shapes. */
  const char* ua_env = getenv("WC_WT_UA");
  if (ua_env && *ua_env && strcmp(ua_env, "none") != 0)
    nva[nnva++] = wt_nv("user-agent", ua_env);
  for (size_t i = 0; i < nnva; ++i)
    fprintf(stderr, "[h3] request %.*s: %.*s\n", (int)nva[i].namelen,
            nva[i].name, (int)nva[i].valuelen, nva[i].value);
  /* A NULL data reader would put FIN on the CONNECT stream; use a reader that
   * reports WOULDBLOCK when no payload is queued so the session stays open. */
  nghttp3_data_reader dr;
  memset(&dr, 0, sizeof dr);
  dr.read_data = wt_h3_read_data;
  rv = nghttp3_conn_submit_request(c->h3, sid, nva, nnva, &dr, c);
  if (rv != 0) {
    fprintf(stderr, "[wt] CONNECT submit: %s\n", nghttp3_strerror(rv));
    return -1;
  }
  wt_flush_pending(c);
  return 0;
}
#endif /* WEBLOX_HAVE_NGHTTP3 */

/* Resolve host:port and create a non-blocking UDP socket. */
static int wt_open_socket(wt_conn* c) {
  char port_text[16];
  snprintf(port_text, sizeof port_text, "%u", c->port);
  struct addrinfo hints;
  memset(&hints, 0, sizeof hints);
  /* The qdmux gateway on this network only answers on IPv4.  An AF_UNSPEC
   * lookup can return an IPv6 address first; `connect` succeeds and the
   * Initial is sent into a hole with no reply and no error (measured
   * 2026-12-04: 1200 B first flight, nothing back).  Ask for IPv4, then
   * fall back to anything. */
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_DGRAM;
  struct addrinfo* res = NULL;
  if (getaddrinfo(c->host, port_text, &hints, &res) != 0 || !res) {
    hints.ai_family = AF_UNSPEC;
    if (getaddrinfo(c->host, port_text, &hints, &res) != 0 || !res) {
      fprintf(stderr, "[wt] cannot resolve %s\n", c->host);
      return -1;
    }
  }
  struct addrinfo* ai = res;
  while (ai && ai->ai_family != AF_INET && ai->ai_family != AF_INET6)
    ai = ai->ai_next;
  if (!ai) { freeaddrinfo(res); return -1; }
  c->sock = socket(ai->ai_family, SOCK_DGRAM, IPPROTO_UDP);
  if (c->sock == WT_BAD_SOCKET) { freeaddrinfo(res); return -1; }
#if defined(_WIN32)
  u_long mode = 1;
  ioctlsocket(c->sock, FIONBIO, &mode);
#else
  int flags = fcntl(c->sock, F_GETFL, 0);
  if (flags >= 0) fcntl(c->sock, F_SETFL, flags | O_NONBLOCK);
#endif
  if (connect(c->sock, ai->ai_addr, (int)ai->ai_addrlen) != 0) {
    int err = wt_last_error();
#if !defined(_WIN32)
    if (err != EINPROGRESS && err != EALREADY)
#else
    if (err != WSAEINPROGRESS && err != WSAEALREADY)
#endif
    {
      wt_socket_close(c->sock);
      c->sock = WT_BAD_SOCKET;
      freeaddrinfo(res);
      return -1;
    }
  }
  memset(&c->remote, 0, sizeof c->remote);
  if (ai->ai_addrlen <= sizeof c->remote) {
    memcpy(&c->remote, ai->ai_addr, ai->ai_addrlen);
    c->remote_len = (socklen_t)ai->ai_addrlen;
  }
  fprintf(stderr, "[wt] remote %s:%u family=%s\n", c->host, c->port,
          ai->ai_family == AF_INET ? "IPv4" : "IPv6");
  freeaddrinfo(res);
  /* ngtcp2 checks every received packet's path against the connection's
   * path.  A NULL local address made ngtcp2_conn_read_pkt dereference a
   * bogus pointer (measured 2026-12-04: SIGSEGV in ngtcp2_addr_eq, frame 1
   * ngtcp2_path_eq).  Record the local endpoint from the socket. */
  memset(&c->local, 0, sizeof c->local);
  c->local_len = sizeof c->local;
  if (getsockname(c->sock, (struct sockaddr*)&c->local, &c->local_len) != 0)
    c->local_len = 0;
  c->sock_connected = 1;
  return 0;
}

static void wt_send_packet(wt_conn* c, const unsigned char* buf, size_t len) {
  if (!c->sock_connected || !len) return;
  wt_pcap_write(1, c, buf, len);
  wt_ssize sent = send(c->sock, (const char*)buf, (int)len, 0);
  if (sent < 0)
    fprintf(stderr, "[wt] send %zu: %s\n", len, strerror(wt_last_error()));
}

static void wt_conn_reset(wt_conn* c) {
#if defined(WEBLOX_HAVE_NGTCP2_TLS)
  if (c->ossl_ctx) ngtcp2_crypto_ossl_ctx_del(c->ossl_ctx);
  if (c->ssl) SSL_free(c->ssl);
  if (c->ssl_ctx) SSL_CTX_free(c->ssl_ctx);
#endif
#if defined(WEBLOX_HAVE_NGTCP2)
  if (c->qc) ngtcp2_conn_del(c->qc);
#endif
#if defined(WEBLOX_HAVE_NGHTTP3) && defined(WEBLOX_HAVE_NGTCP2)
  while (c->pending) {
    wt_write* next = c->pending->next;
    wt_write_free(c, c->pending);
    c->pending = next;
  }
  wt_write_free(c, c->sending);
#endif
#if defined(WEBLOX_HAVE_NGHTTP3)
  if (c->h3) nghttp3_conn_del(c->h3);
#endif
  if (c->sock != WT_BAD_SOCKET) wt_socket_close(c->sock);
  memset(c, 0, sizeof *c);
  c->sock = WT_BAD_SOCKET;
}

static void wt_raw_push(wt_conn* c, int64_t stream_id,
                        const unsigned char* data, size_t len, int fin) {
  wt_raw* w = (wt_raw*)calloc(1, sizeof *w);
  if (!w) return;
  if (len) {
    w->data = (unsigned char*)malloc(len);
    if (!w->data) { free(w); return; }
    memcpy(w->data, data, len);
  }
  w->len = len;
  w->stream_id = stream_id;
  w->fin = fin;
  if (c->raw_tail) c->raw_tail->next = w;
  else c->raw = w;
  c->raw_tail = w;
}

/* Write host-owned stream bytes (the control SETTINGS) as QUIC STREAM
 * frames.  A full packet leaves the rest queued for the next pump. */
static void wt_flush_raw(wt_conn* c) {
#if defined(WEBLOX_HAVE_NGTCP2)
  for (int pass = 0; c->raw && c->qc && pass < 8; ++pass) {
    wt_raw* w = c->raw;
    ngtcp2_vec vec;
    vec.base = w->data ? w->data + w->off : NULL;
    vec.len = w->len - w->off;
    ngtcp2_ssize datalen = 0;
    ngtcp2_ssize nwrite = ngtcp2_conn_writev_stream(
        c->qc, &c->qpath, NULL, c->pkt, sizeof c->pkt, &datalen,
        w->fin ? NGTCP2_WRITE_STREAM_FLAG_FIN : NGTCP2_WRITE_STREAM_FLAG_NONE,
        w->stream_id, w->len ? &vec : NULL, w->len ? 1 : 0, wt_now_us());
    if (nwrite < 0) {
      fprintf(stderr, "[wt] control stream: %s\n", ngtcp2_strerror((int)nwrite));
      return;
    }
    if (nwrite > 0) {
      fprintf(stderr, "[wt] control stream %lld: %ld B (data %ld)\n",
              (long long)w->stream_id, (long)nwrite, (long)datalen);
      wt_send_packet(c, c->pkt, (size_t)nwrite);
    }
    if (datalen > 0) w->off += (size_t)datalen;
    if (w->off >= w->len) {
      c->raw = w->next;
      if (!c->raw) c->raw_tail = NULL;
      free(w->data);
      free(w);
      continue;
    }
    /* A write can produce an ACK-only packet and leave our bytes queued
     * (measured 2026-12-04: the SETTINGS reached the peer after the
     * CONNECT HEADERS).  Retry while packets are still produced. */
    if (nwrite <= 0) return;
  }
#else
  (void)c;
#endif
}

/* Feed h3 data queued by write_stream_js into QUIC frames on this pump. */
static void wt_flush_pending(wt_conn* c) {
#if defined(WEBLOX_HAVE_NGTCP2) && defined(WEBLOX_HAVE_NGHTTP3)
  if (!c->qc || !c->h3 || !c->handshake_done) return;
  for (int pass = 0; pass < 16; ++pass) {
    nghttp3_vec hvec[4];
    int64_t sid = -1;
    int fin = 0;
    nghttp3_ssize nvec = nghttp3_conn_writev_stream(c->h3, &sid, &fin, hvec, 4);
    if (nvec <= 0 || sid < 0) return;
    {
      size_t queued = 0;
      for (nghttp3_ssize k = 0; k < nvec; ++k) queued += hvec[k].len;
      fprintf(stderr, "[h3] queued stream=%lld vecs=%d bytes=%zu\n",
              (long long)sid, (int)nvec, queued);
    }
    ngtcp2_vec vec[4];
    for (nghttp3_ssize i = 0; i < nvec; ++i) {
      vec[i].base = hvec[i].base;
      vec[i].len = hvec[i].len;
    }
    ngtcp2_ssize datalen = 0;
    ngtcp2_ssize nwrite = ngtcp2_conn_writev_stream(
        c->qc, &c->qpath, NULL, c->pkt, sizeof c->pkt, &datalen,
        NGTCP2_WRITE_STREAM_FLAG_NONE, sid, vec, (size_t)nvec, wt_now_us());
    fprintf(stderr, "[h3] write stream=%lld bytes=%ld dl=%ld\n",
            (long long)sid, (long)nwrite, (long)datalen);
    if (nwrite > 0) wt_send_packet(c, c->pkt, (size_t)nwrite);
    if (datalen > 0) nghttp3_conn_add_write_offset(c->h3, sid, (uint64_t)datalen);
    if (c->sending) {
      wt_write* w = c->sending;
      c->sending = NULL;
      if (datalen > 0 && (size_t)datalen < w->len - w->off) {
        /* Partial write: retry the remainder on the next pump. */
        w->off += (size_t)datalen;
        w->next = c->pending;
        c->pending = w;
        if (!c->pending_tail) c->pending_tail = w;
      } else {
        wt_write_free(c, w);
      }
    }
    if (nwrite < 0 && nwrite != NGTCP2_ERR_WRITE_MORE) {
      fprintf(stderr, "[wt] h3 write: %s\n", ngtcp2_strerror((int)nwrite));
      return;
    }
  }
#else
  (void)c;
#endif
}

/* ------------------------------------------------------------------------- */
/* Engine -> host imports                                                     */
/* ------------------------------------------------------------------------- */

u32 w2c_env_rbx_wasm_rna_is_supported_js(struct w2c_env* env) {
  (void)env;
#if WT_BACKEND_READY
  static int logged;
  if (!logged) {
    logged = 1;
    fprintf(stderr, "[wt] is_supported_js -> 1\n");
  }
  return 1;
#else
  wt_log_once("is_supported_js -> 0 (no backend)");
  return 0;
#endif
}

static void wt_conn_start(u32 id, const char* url_text, u32 hashes,
                          u32 nhashes, u32 data, u32 head, u32 tail,
                          u32 slot, u32 nslots) {
  fprintf(stderr, "[wt] connect id=%u url=%.160s\n", id, url_text);

  wt_conn* conn = NULL;
  for (int i = 0; i < WT_CONN_MAX; ++i)
    if (!g_conns[i].used) { conn = &g_conns[i]; break; }
  if (!conn) { wt_signal_connect_error(&(wt_conn){.id = id}, -1); return; }
  memset(conn, 0, sizeof *conn);
  conn->connect_status = -1;
  conn->sock = WT_BAD_SOCKET;
  conn->used = 1;
  conn->id = id;
  snprintf(conn->url, sizeof conn->url, "%s", url_text);
  conn->ring_data = data;
  conn->ring_head = head;
  conn->ring_tail = tail;
  conn->ring_slot = slot ? slot : 1500;
  conn->ring_nslots = nslots ? nslots : 1;
  if ((conn->ring_nslots & (conn->ring_nslots - 1)) != 0) {
    fprintf(stderr, "[wt] ring slot count %u is not a power of two\n", nslots);
    conn->ring_nslots = 1;
  }

  /* Certificate hashes are guest pointers to NUL-terminated hex strings. */
  u32 count = nhashes < WT_PIN_MAX ? nhashes : WT_PIN_MAX;
  for (u32 i = 0; i < count; ++i) {
    const unsigned char* slot_bytes = guest_ptr(hashes + (u64)i * 4u, 4);
    if (!slot_bytes) continue;
    u32 pin_addr;
    memcpy(&pin_addr, slot_bytes, 4);
    const char* pin = guest_str(pin_addr);
    if (*pin) {
      snprintf(conn->pins[conn->npins], WT_PIN_LEN, "%s", pin);
      ++conn->npins;
    }
  }
  if (conn->npins)
    fprintf(stderr, "[wt] %u certificate pin(s) from joinScript\n", conn->npins);

  /* Parse https://host[:port]/path. */
  const char* scheme = strstr(url_text, "://");
  const char* host_start = scheme ? scheme + 3 : url_text;
  const char* slash = strchr(host_start, '/');
  size_t host_len = slash ? (size_t)(slash - host_start) : strlen(host_start);
  if (host_len >= sizeof conn->host) host_len = sizeof conn->host - 1;
  memcpy(conn->host, host_start, host_len);
  conn->host[host_len] = '\0';
  conn->port = 443;
  char* colon = strrchr(conn->host, ':');
  if (colon && colon[1] >= '0' && colon[1] <= '9') {
    conn->port = (unsigned short)atoi(colon + 1);
    *colon = '\0';
  }
  snprintf(conn->path, sizeof conn->path, "/%s", slash ? slash + 1 : "");

#if WT_BACKEND_READY
  if (wt_open_socket(conn) != 0) {
    wt_signal_connect_error(conn, -2);
    wt_conn_reset(conn);
    return;
  }

  conn->ssl_ctx = SSL_CTX_new(TLS_client_method());
  if (!conn->ssl_ctx) {
    wt_signal_connect_error(conn, -3);
    wt_conn_reset(conn);
    return;
  }
  SSL_CTX_set_default_verify_paths(conn->ssl_ctx);
  SSL_CTX_set_verify(conn->ssl_ctx, SSL_VERIFY_PEER, wt_verify_cert);
  SSL_CTX_set_msg_callback(conn->ssl_ctx, wt_tls_msg);
  /* `WC_WT_KEYLOG=<path>` writes the TLS traffic secrets, so the captured
   * 1-RTT packets can be decrypted to see what the peer actually receives. */
  SSL_CTX_set_keylog_callback(conn->ssl_ctx, wt_keylog_cb);
  conn->ssl = SSL_new(conn->ssl_ctx);
  if (!conn->ssl || ngtcp2_crypto_ossl_ctx_new(&conn->ossl_ctx, conn->ssl) != 0) {
    wt_signal_connect_error(conn, -3);
    wt_conn_reset(conn);
    return;
  }
  ngtcp2_crypto_ossl_ctx_set_ssl(conn->ossl_ctx, conn->ssl);
  if (ngtcp2_crypto_ossl_configure_client_session(conn->ssl) != 0) {
    wt_signal_connect_error(conn, -3);
    wt_conn_reset(conn);
    return;
  }
  conn->conn_ref.get_conn = conn_ref_get;
  conn->conn_ref.user_data = conn;
  SSL_set_app_data(conn->ssl, &conn->conn_ref);
  SSL_set_connect_state(conn->ssl);
  /* OpenSSL 3.5 offers X25519MLKEM768 first and its ClientHello grows to
   * 1524 B, so it spans two Initial packets (measured 2026-12-04: 1524 B
   * ClientHello, CRYPTO 0..1027 in PN 1 and 1027..1524 in PN 2; the server
   * ACKed only PN 1 and sent no ServerHello).  Offer the classic TLS 1.3
   * groups so the hello fits one 1200 B Initial, the way Chrome's does for
   * this endpoint.  Groups are a TLS preference: the server still chooses. */
  SSL_set1_groups_list(conn->ssl, "X25519:P-256:P-384");
  static const unsigned char alpn[] = {2, 'h', '3'};
  SSL_set_alpn_protos(conn->ssl, alpn, sizeof alpn);
  SSL_set_tlsext_host_name(conn->ssl, conn->host);

  ngtcp2_callbacks callbacks;
  memset(&callbacks, 0, sizeof callbacks);
  callbacks.client_initial = ngtcp2_crypto_client_initial_cb;
  callbacks.recv_crypto_data = wt_recv_crypto_data;
  callbacks.handshake_completed = wt_handshake_completed;
  callbacks.encrypt = ngtcp2_crypto_encrypt_cb;
  callbacks.decrypt = ngtcp2_crypto_decrypt_cb;
  callbacks.hp_mask = ngtcp2_crypto_hp_mask_cb;
  callbacks.recv_retry = ngtcp2_crypto_recv_retry_cb;
  callbacks.extend_max_local_streams_bidi = NULL;
  callbacks.rand = wt_rand;
  callbacks.update_key = ngtcp2_crypto_update_key_cb;
  callbacks.delete_crypto_aead_ctx = ngtcp2_crypto_delete_crypto_aead_ctx_cb;
  callbacks.delete_crypto_cipher_ctx = ngtcp2_crypto_delete_crypto_cipher_ctx_cb;
  callbacks.version_negotiation = ngtcp2_crypto_version_negotiation_cb;
  callbacks.get_new_connection_id2 = wt_new_cid;
  callbacks.get_path_challenge_data2 = ngtcp2_crypto_get_path_challenge_data2_cb;
  callbacks.recv_stream_data = wt_recv_stream_data;
  callbacks.acked_stream_data_offset = wt_acked_stream_data;
  callbacks.recv_datagram = wt_recv_datagram;
  callbacks.ack_datagram = wt_ack_datagram;
  callbacks.lost_datagram = wt_lost_datagram;

  ngtcp2_cid dcid, scid;
  if (RAND_bytes(dcid.data, NGTCP2_MIN_INITIAL_DCIDLEN) != 1 ||
      RAND_bytes(scid.data, 8) != 1) {
    wt_signal_connect_error(conn, -3);
    wt_conn_reset(conn);
    return;
  }
  dcid.datalen = NGTCP2_MIN_INITIAL_DCIDLEN;
  scid.datalen = 8;
  memset(&conn->qpath, 0, sizeof conn->qpath);
  conn->qpath.local.addr = (struct sockaddr*)&conn->local;
  conn->qpath.local.addrlen = conn->local_len;
  conn->qpath.remote.addr = (struct sockaddr*)&conn->remote;
  conn->qpath.remote.addrlen = conn->remote_len;
  ngtcp2_settings settings;
  ngtcp2_transport_params params;
  ngtcp2_settings_default(&settings);
  ngtcp2_transport_params_default(&params);
  settings.initial_ts = wt_now_us();
  /* ngtcp2_transport_params_default zeroes every stream limit, so leaving
   * these unset advertises zero credit for the server's streams.  The server
   * then cannot send its own control/QPACK streams, never completes its side
   * of h3, and never answers the CONNECT (measured 2026-12-04: Chrome's
   * WebTransport CONNECT got a reply, the host's identical request did
   * not).  Grant the same credit Chrome does. */
  params.initial_max_streams_bidi = 100;
  params.initial_max_streams_uni = 3;
  params.initial_max_stream_data_bidi_local = 128 * 1024;
  params.initial_max_stream_data_bidi_remote = 128 * 1024;
  params.initial_max_stream_data_uni = 128 * 1024;
  params.initial_max_data = 1024 * 1024;
  params.max_datagram_frame_size = 1200;
  int rv = ngtcp2_conn_client_new(&conn->qc, &dcid, &scid, &conn->qpath,
                                  NGTCP2_PROTO_VER_V1, &callbacks, &settings,
                                  &params, NULL, conn);
  if (rv != 0) {
    fprintf(stderr, "[wt] QUIC connect: %s\n", ngtcp2_strerror(rv));
    wt_signal_connect_error(conn, rv);
    wt_conn_reset(conn);
    return;
  }
  ngtcp2_conn_set_tls_native_handle(conn->qc, conn->ossl_ctx);

  nghttp3_callbacks h3cb;
  memset(&h3cb, 0, sizeof h3cb);
  h3cb.recv_data = wt_h3_recv_data;
  h3cb.recv_header = wt_h3_recv_header;
  h3cb.end_headers = wt_h3_end_headers;
  h3cb.stream_close = wt_h3_stream_close;
  h3cb.recv_settings2 = wt_h3_recv_settings2;
  h3cb.rand = wt_h3_rand;
  nghttp3_settings h3settings;
  nghttp3_settings_default(&h3settings);
  /* RFC 9220 extended CONNECT and RFC 9297 HTTP/3 datagrams.  nghttp3 1.19
   * has no API for draft-02's SETTINGS_ENABLE_WEBTRANSPORT (0x2b603742); see
   * docs/JOIN.md for that remaining gap. */
  h3settings.enable_connect_protocol = 1;
  h3settings.h3_datagram = 1;
  rv = nghttp3_conn_client_new(&conn->h3, &h3cb, &h3settings, NULL, conn);
  if (rv != 0) {
    fprintf(stderr, "[wt] h3 client: %s\n", nghttp3_strerror(rv));
    wt_signal_connect_error(conn, rv);
    wt_conn_reset(conn);
    return;
  }
  fprintf(stderr, "[wt] QUIC/h3 client created for %s:%u\n", conn->host, conn->port);
  /* A new client sends nothing until asked: the pump writes only when
   * `ngtcp2_conn_get_expiry` has passed, which does not fire the first
   * flight (measured 2026-12-03: client created, no CONNECT, nothing sent).
   * Write the Initial here so the handshake starts. */
  ngtcp2_ssize first = ngtcp2_conn_write_pkt(conn->qc, &conn->qpath, NULL,
                                             conn->pkt, sizeof conn->pkt,
                                             (ngtcp2_tstamp)wt_now_us());
  if (first > 0) {
    wt_send_packet(conn, conn->pkt, (size_t)first);
    fprintf(stderr, "[wt] first flight %ld bytes\n", (long)first);
  } else {
    fprintf(stderr, "[wt] first flight: %s\n", ngtcp2_strerror((int)first));
  }
#else
  wt_log_once("connect_js handshake (ngtcp2 + nghttp3 + TLS required)");
  wt_signal_connect_error(conn, -1200);
#endif
}

/* Argument order, read from WebClient.js `ja(...)` (1ef, 165,774 B):
 *   id, url, certHashes[], count, receiveDataPtr, receiveHeadPtr,
 *   receiveTailPtr, receiveSlotSize, receiveSlotCount,
 *   then four flags and a stats-poll interval.
 *
 * 1ef added that 14th argument at the end; f807 passed 13.  The JS hands it
 * straight to `setInterval(statsPoll, ms)`, so it is a stats poll period, and a
 * native transport with no timer ignores it.  The four flags are: tenth,
 * stream-error reporting; eleventh, fixConnOwnership; twelfth, a datagram
 * writable-compat mode; thirteenth, handshake reporting.  Only the first nine
 * arguments are used here. */
void w2c_env_rbx_wasm_rna_connect_js(struct w2c_env* env, u32 id, u32 url,
                                     u32 hashes, u32 nhashes, u32 data,
                                     u32 head, u32 tail, u32 slot, u32 nslots,
                                     u32 a, u32 b, u32 c, u32 d,
                                     u32 stats_interval_ms) {
  (void)env; (void)a; (void)b; (void)c; (void)d; (void)stats_interval_ms;
  // This engine calls connect from a task main runs for the network worker
  // (the qdmux connect is preceded by `notify target=main self=<worker>`), so
  // the connection and its callbacks live on main.
  g_wt_signal_inst = weblox_fiber_instance();
  fprintf(stderr, "[wt] connect owner inst=%p main=%d\n",
          (void*)g_wt_signal_inst, weblox_fiber_on_main_thread());
  wt_conn_start(id, guest_str(url), hashes, nhashes, data, head, tail, slot,
                nslots);
}

bool wt_connect(const char* url) {
  if (!url || !*url) return false;
  if (!wt_init()) return false;
  /* No engine rings and no pins: the host cannot hand the engine buffers it
   * does not own, and certificate pinning is checked only when pins exist. */
  wt_conn_start(0, url, 0, 0, 0, 0, 0, 0, 0);
  return true;
}

void w2c_env_rbx_wasm_rna_open_stream_js(struct w2c_env* env, u32 id, u32 sid) {
  (void)env;
  wt_conn* conn = conn_get(id);
  fprintf(stderr, "[wt] open_stream_js id=%u sid=%u conn=%s hs=%d qc=%d\n", id, sid,
          conn ? "yes" : "no", conn ? conn->handshake_done : -1,
          conn && conn->qc ? 1 : 0);
  if (!conn) return;
#if defined(WEBLOX_HAVE_NGTCP2) && defined(WEBLOX_HAVE_NGHTTP3)
  if (conn->qc && conn->handshake_done && conn->nstreams < WT_STREAM_MAX) {
    /* draft-02 section 4.3: a WebTransport stream is a QUIC unidirectional
     * stream that starts with the stream type 0x54 and the session id
     * (0), both varints.  Chrome's own streams begin `40 54 00`
     * (measured 2026-12-04). */
    int64_t qsid = -1;
    int rv = ngtcp2_conn_open_uni_stream(conn->qc, &qsid, NULL);
    if (rv != 0) {
      fprintf(stderr, "[wt] open_stream: %s\n", ngtcp2_strerror(rv));
      return;
    }
    static const unsigned char header[3] = {0x40, 0x54, 0x00};
    wt_raw_push(conn, qsid, header, sizeof header, 0);
    wt_flush_raw(conn);
    int i = conn->nstreams;
    conn->guest_sid[i] = sid ? (int64_t)sid : (int64_t)(i + 1);
    conn->quic_sid[i] = qsid;
    ++conn->nstreams;
    fprintf(stderr, "[wt] open_stream guest=%u quic=%lld\n", sid,
            (long long)qsid);
    wt_flush_raw(conn);
    return;
  }
#endif
  for (int i = 0; i < WT_STREAM_MAX; ++i)
    if (!conn->streams[i]) {
      conn->streams[i] = sid ? (int64_t)sid : 1;
      break;
    }
  wt_log_once("open_stream_js (no QUIC backend)");
}

void w2c_env_rbx_wasm_rna_write_stream_js(struct w2c_env* env, u32 id, u32 sid,
                                          u32 ptr, u32 len) {
  (void)env;
  static int write_logged;
  if (write_logged++ < 5)
    fprintf(stderr, "[wt] write_stream_js id=%u sid=%u len=%u\n", id, sid, len);
  wt_conn* conn = conn_get(id);
  const unsigned char* bytes = guest_ptr(ptr, len);
  if (!conn || !bytes) {
    wt_log_once("write_stream_js (bad connection or guest buffer)");
    return;
  }
#if defined(WEBLOX_HAVE_NGTCP2) && defined(WEBLOX_HAVE_NGHTTP3)
  /* Engine streams are the QUIC uni streams open_stream_js created; the
   * CONNECT stream is the only nghttp3 stream in this session. */
  for (int i = 0; i < conn->nstreams; ++i)
    if (conn->guest_sid[i] == (int64_t)sid) {
      if (len) wt_raw_push(conn, conn->quic_sid[i], bytes, len, 0);
      wt_flush_raw(conn);
      return;
    }
  if (!conn->h3 || !len) return;
  wt_write* w = (wt_write*)calloc(1, sizeof *w);
  if (!w) return;
  w->data = (unsigned char*)malloc(len);
  if (!w->data) { free(w); return; }
  memcpy(w->data, bytes, len);
  w->len = len;
  w->stream_id = sid ? (int64_t)sid : conn->connect_stream;
  if (conn->pending_tail) conn->pending_tail->next = w;
  else conn->pending = w;
  conn->pending_tail = w;
  nghttp3_conn_resume_stream(conn->h3, w->stream_id);
  wt_flush_pending(conn);
#else
  wt_log_once("write_stream_js (h3 DATA)");
#endif
}

void w2c_env_rbx_wasm_rna_send_datagram_js(struct w2c_env* env, u32 id, u32 ptr,
                                           u32 len, u32 hi, u32 lo) {
  (void)env;
  static int dgram_logged;
  if (dgram_logged++ < 5)
    fprintf(stderr, "[wt] send_datagram_js id=%u len=%u hi=%u lo=%u\n", id, len, hi, lo);
  wt_conn* conn = conn_get(id);
  const unsigned char* bytes = guest_ptr(ptr, len);
  u32 args[3] = {id, hi, lo};
  if (!conn || !bytes) {
    wt_signal("rbx_wasm_rna_on_datagram_lost", args, 3);
    return;
  }
#if defined(WEBLOX_HAVE_NGTCP2) && defined(WEBLOX_HAVE_NGHTTP3)
  if (conn->qc && conn->handshake_done) {
    ngtcp2_vec vec;
    vec.base = (uint8_t*)(uintptr_t)bytes;
    vec.len = len;
    int accepted = 0;
    ngtcp2_ssize nwrite = ngtcp2_conn_writev_datagram(
        conn->qc, &conn->qpath, NULL, conn->pkt, sizeof conn->pkt, &accepted,
        NGTCP2_WRITE_DATAGRAM_FLAG_NONE, ((u64)hi << 32) | lo, &vec, 1,
        wt_now_us());
    if (nwrite > 0) {
      wt_send_packet(conn, conn->pkt, (size_t)nwrite);
      fprintf(stderr, "[wt] datagram out %u B\n", len);
      /* Not an ack: the ack_datagram/lost_datagram callbacks report the
       * frame's fate once the peer acknowledges or the packet is declared
       * lost.  Only report loss here if the frame did not fit this packet. */
      if (!accepted)
        wt_signal("rbx_wasm_rna_on_datagram_lost", args, 3);
      return;
    }
    if (nwrite < 0)
      fprintf(stderr, "[wt] datagram: %s\n", ngtcp2_strerror((int)nwrite));
  }
#else
  wt_log_once("send_datagram_js (QUIC datagram)");
#endif
  wt_signal("rbx_wasm_rna_on_datagram_lost", args, 3);
}

void w2c_env_rbx_wasm_rna_pause_stream_read_js(struct w2c_env* env, u32 id, u32 sid) {
  (void)env;
  wt_conn* c = conn_get(id);
  if (c && sid < WT_STREAM_MAX) c->paused[sid] = 1;
}

void w2c_env_rbx_wasm_rna_resume_stream_read_js(struct w2c_env* env, u32 id, u32 sid) {
  (void)env;
  wt_conn* c = conn_get(id);
  if (c && sid < WT_STREAM_MAX) c->paused[sid] = 0;
}

void w2c_env_rbx_wasm_rna_shutdown_stream_read_js(struct w2c_env* env, u32 id, u32 sid) {
  (void)env; (void)id; (void)sid;
  wt_log_once("shutdown_stream_read_js");
}

void w2c_env_rbx_wasm_rna_shutdown_stream_write_js(struct w2c_env* env, u32 id, u32 sid) {
  (void)env;
  wt_conn* conn = conn_get(id);
#if defined(WEBLOX_HAVE_NGTCP2) && defined(WEBLOX_HAVE_NGHTTP3)
  if (conn) {
    for (int i = 0; i < conn->nstreams; ++i)
      if (conn->guest_sid[i] == (int64_t)sid) {
        wt_raw_push(conn, conn->quic_sid[i], NULL, 0, 1);
        wt_flush_raw(conn);
        return;
      }
  }
  if (conn && conn->h3) {
    int64_t stream = sid ? (int64_t)sid : conn->connect_stream;
    for (wt_write* w = conn->pending; w; w = w->next)
      if (w->stream_id == stream) w->fin = 1;
    /* An empty final write ensures the reader can emit FIN even with no data. */
    wt_write* fin = (wt_write*)calloc(1, sizeof *fin);
    if (fin) {
      fin->stream_id = stream;
      fin->fin = 1;
      if (conn->pending_tail) conn->pending_tail->next = fin;
      else conn->pending = fin;
      conn->pending_tail = fin;
      nghttp3_conn_resume_stream(conn->h3, stream);
      wt_flush_pending(conn);
    }
  }
#else
  (void)conn;
  wt_log_once("shutdown_stream_write_js (h3 FIN)");
#endif
}

void w2c_env_rbx_wasm_rna_receive_ring_consumed_js(struct w2c_env* env, u32 id,
                                                    u32 stream, u32 count) {
  (void)env; (void)stream;
  wt_conn* conn = conn_get(id);
  if (conn && conn->ring_tail) guest_put_u32(conn->ring_tail, count);
}

void w2c_env_rbx_wasm_rna_send_connection_close_js(struct w2c_env* env, u32 id) {
  (void)env;
  wt_conn* conn = conn_get(id);
  if (!conn) return;
#if defined(WEBLOX_HAVE_NGTCP2)
  if (conn->qc) {
    unsigned char buf[WT_PKT_LEN];
    ngtcp2_ccerr ccerr;
    ngtcp2_ccerr_default(&ccerr);
    ccerr.error_code = NGTCP2_NO_ERROR;
    ngtcp2_ssize n = ngtcp2_conn_write_connection_close(
        conn->qc, &conn->qpath, NULL, buf, sizeof buf, &ccerr, wt_now_us());
    if (n > 0) wt_send_packet(conn, buf, (size_t)n);
  }
#else
  wt_log_once("send_connection_close_js");
#endif
}

void w2c_env_rbx_wasm_rna_close_js(struct w2c_env* env, u32 id) {
  (void)env;
  wt_conn* conn = conn_get(id);
  if (!conn) return;
  wt_conn_reset(conn);
  u32 args[1] = {id};
  wt_signal("rbx_wasm_rna_on_close_complete", args, 1);
}

/* ------------------------------------------------------------------------- */
/* Public lifecycle / I/O pump                                               */
/* ------------------------------------------------------------------------- */

bool wt_init(void) {
  if (g_initialized) return true;
  memset(g_conns, 0, sizeof g_conns);
  g_initialized = 1;
  wt_pcap_open();
#if defined(_WIN32)
  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) g_sockets_ready = 1;
#else
  g_sockets_ready = 1;
#endif
#if WT_BACKEND_READY
  ngtcp2_crypto_ossl_init();
  fprintf(stderr, "[wt] ngtcp2/nghttp3 RNA layer ready (ALPN h3)\n");
#else
  wt_log_once("QUIC backend (ngtcp2 + nghttp3 + TLS required)");
#endif
  return true;
}

void wt_shutdown(void) {
  for (int i = 0; i < WT_CONN_MAX; ++i)
    if (g_conns[i].used) wt_conn_reset(&g_conns[i]);
#if WT_BACKEND_READY
  ngtcp2_crypto_ossl_free();
#endif
#if defined(_WIN32)
  if (g_sockets_ready) WSACleanup();
#endif
  g_sockets_ready = 0;
  g_initialized = 0;
  if (g_pcap.fp) {
    fclose(g_pcap.fp);
    g_pcap.fp = NULL;
  }
}

void wt_pump(void) {
#if WT_BACKEND_READY
  if (!g_sockets_ready) return;
  for (int i = 0; i < WT_CONN_MAX; ++i) {
    wt_conn* c = &g_conns[i];
    if (!c->used || !c->qc) continue;

    /* The control stream is host-owned; flush it before h3 streams. */
    wt_flush_raw(c);

    /* Incoming UDP datagrams -> QUIC -> h3 -> engine receive ring. */
    for (int n = 0; n < 16; ++n) {
      fd_set readfds;
      FD_ZERO(&readfds);
      FD_SET(c->sock, &readfds);
      struct timeval tv = {0, 0};
      if (select((int)c->sock + 1, &readfds, NULL, NULL, &tv) <= 0 ||
          !FD_ISSET(c->sock, &readfds))
        break;
      wt_ssize nread = recv(c->sock, (char*)c->pkt, sizeof c->pkt, 0);
      if (nread <= 0) break;
      wt_pcap_write(0, c, c->pkt, (size_t)nread);
      ngtcp2_pkt_info pi;
      memset(&pi, 0, sizeof pi);
      /* A fresh clock on every call: ngtcp2 asserts a non-decreasing
       * timestamp, and wt_flush_raw above already advanced it. */
      int rv = ngtcp2_conn_read_pkt(c->qc, &c->qpath, &pi, c->pkt,
                                    (size_t)nread,
                                    (ngtcp2_tstamp)wt_now_us());
      fprintf(stderr,
              "[wt] read %ld B rv=%d hs=%d closing=%d draining=%d\n",
              (long)nread, rv,
              ngtcp2_conn_get_handshake_completed(c->qc) != 0,
              ngtcp2_conn_in_closing_period(c->qc) != 0,
              ngtcp2_conn_in_draining_period(c->qc) != 0);
      if (rv != 0 && rv != NGTCP2_ERR_DRAINING) {
        fprintf(stderr, "[wt] read pkt: %s\n", ngtcp2_strerror(rv));
        wt_signal_connect_error(c, rv);
        wt_conn_reset(c);
        break;
      }
    }
    if (!c->used) continue;

    /* Retransmission / keep-alive packets.  `write_pkt` runs on every pump,
     * not only when a timer expired: a Retry makes the client resend the
     * Initial with the server's token at once, and `ngtcp2_conn_get_expiry`
     * did not report that.  Measured 2026-12-04: the server's only reply was
     * a 113 B Retry from :62090 (pcap: `f0` long header, kind 3, our SCID as
     * DCID, a 20 B server SCID and a 62 B token) and nothing was sent back
     * after it. */
    if (ngtcp2_conn_get_expiry(c->qc) <= (ngtcp2_tstamp)wt_now_us())
      ngtcp2_conn_handle_expiry(c->qc, (ngtcp2_tstamp)wt_now_us());
    ngtcp2_ssize nwrite = ngtcp2_conn_write_pkt(
        c->qc, &c->qpath, NULL, c->pkt, sizeof c->pkt,
        (ngtcp2_tstamp)wt_now_us());
    if (nwrite > 0) wt_send_packet(c, c->pkt, (size_t)nwrite);
    if (c->handshake_done && !c->connect_opened && !c->connect_sent &&
        c->h3)
      wt_open_h3_connect(c);
    wt_flush_pending(c);
  }
#else
  wt_log_once("wt_pump (QUIC I/O loop)");
#endif
}

/* 0.749 adds an asynchronous WebTransport capability probe.  The browser
 * implementation constructs `new WebTransport(url, {allowPooling:false,
 * requireUnreliable:true})`, races `ready` against a timeout, and stores one of
 * "unsupported", "invalid_url", "failed", "timed_out" or "succeeded".  The
 * engine later takes that string into guest memory.  The native host has a
 * real QUIC/h3 backend, so report success here and let the actual connect
 * import exercise it. */
static char g_wt_probe_result[16];
static int g_wt_probe_pending;

void w2c_env_js_web_client_start_webtransport_probe(struct w2c_env* env,
                                                    u32 url, u32 timeout_ms) {
  (void)env;
  const char* target = guest_str(url);
  memcpy(g_wt_probe_result, "succeeded", sizeof "succeeded");
  g_wt_probe_pending = 1;
  fprintf(stderr, "[wt] probe: succeeded url=%.160s timeout=%u\n", target,
          timeout_ms);
}

u32 w2c_env_js_web_client_take_webtransport_probe_result(struct w2c_env* env,
                                                         u32 ptr, u32 len) {
  (void)env;
  if (!g_wt_probe_pending) return 0;
  g_wt_probe_pending = 0;
  size_t n = strlen(g_wt_probe_result);
  if (n > len) n = len;
  if (n) memcpy(guest_ptr(ptr, n), g_wt_probe_result, n);
  return 1;
}
