#!/usr/bin/env python3
"""Drive Chrome through CDP against the web play page and record what it does.

The page's own client-side gate is the `guac-v2/v1/playtest-access` fetch: it
redirects to www.roblox.com unless the reply is `{"hasAccess": true}`.  This
script answers that fetch with `Fetch.fulfillRequest` -- no extension is loaded
for the run -- injects the `.ROBLOSECURITY` cookie with `Network.setCookie`,
and wraps the page's `WebAssembly` imports and exports at `document_start`.
The wrappers record which engine calls the page makes, in order and with a
sample of their arguments, so the host's embind order can be compared against
a real join.  Every attached target gets Network enabled too: measured
2026-12-03, the join is a worker's
`POST https://gamejoin.roblox.com/v1/join-game`, and the page session never
sees it.

Chrome is launched with `WEBGPU_FLAGS`: the page selects WebGPU and has no
WebGL fallback, so without a WebGPU adapter it logs `[WasmPlayer] startup
failed: ... did not provide a WebGPU adapter.` and never instantiates the
engine.  On Linux the adapter needs Chrome's Vulkan backend (measured
2026-12-03 on Chrome 158 / Mesa 25.0.7; see README Findings).  Extra switches
can be added with a repeatable `--chrome-arg`.

With `--attach` the script drives the Chrome already listening on `--port`
instead of launching one, and leaves it running -- use that after a person has
logged in.  No extension is needed at all: `Fetch.fulfillRequest` answers the
gate on the attached page session too (measured 2026-12-03: a Chrome whose
profile has no unpacked extension joined, title "Crossroads").

`--fresh` deletes the profile first.  The default keeps it, so a login and a
loaded extension survive between runs.  `--keep` leaves the launched Chrome
running at the end.

Outputs (under /tmp by default):
  cdp-rbxlog.json    page instrumentation (imports/exports/console/ws/wt)
  cdp-workers.json    every attached worker realm's own record: the engine's
                      network thread is one of these, and `connect_js` only
                      appears here (measured 2026-12-03)
  cdp-net.json        HTTP requests, WebSockets, WebTransports, any realm's
  cdp-console.log    page console as plain lines
  cdp-chrome.log     Chrome's own stderr
  cdp-final.png      screenshot when the run ends

The cookie value is read from the file and never printed or written.

Usage:
  python3 tools/cdp_join.py --duration 100
  python3 tools/cdp_join.py --place-id 1818 --keep
"""

import argparse
import asyncio
import base64
import json
import os
import shutil
import subprocess
import sys
import time
import urllib.request

import websockets


INSTRUMENT_JS = r"""
(() => {
  const G = globalThis;
  if (G.__rbxlog) return;
  const log = (G.__rbxlog = {
    t0: (performance || Date).now(),
    imports: {}, order: [], exports: {}, orderExports: [],
    wasm: [], http: [], ws: [], wt: [], console: [], errors: [], wrapFailed: []
  });
  const MAXSAMP = 6;
  const t = () => +(((performance || Date).now()) - log.t0).toFixed(0);
  const summarize = (v) => {
    try {
      if (typeof v === 'number') return v;
      if (typeof v === 'string') return 'str:' + v.slice(0, 160);
      if (v && typeof v.byteLength === 'number') return 'mem:' + v.byteLength;
      if (v && Array.isArray(v)) return 'arr[' + v.length + ']';
      if (v && v.constructor) return v.constructor.name;
      return typeof v;
    } catch (e) { return '?'; }
  };
  function wrapImports(imports, where) {
    if (!imports || typeof imports !== 'object') return;
    for (const ns of Object.keys(imports)) {
      const mod = imports[ns];
      if (!mod || typeof mod !== 'object') continue;
      for (const name of Object.keys(mod)) {
        if (typeof mod[name] !== 'function') continue;
        const key = ns + '.' + name;
        let rec = log.imports[key];
        if (!rec) {
          // `created` is when the page handed us the import object; `first` is
          // the first call, set on the call below, so it orders real use.
          rec = log.imports[key] = { n: 0, created: t(), first: null, where: where, s: [] };
          log.order.push(key);
        }
        const fn = mod[name];
        mod[name] = function () {
          if (rec.n++ === 0) rec.first = t();
          if (rec.s.length < MAXSAMP) {
            const a = [];
            for (let i = 0; i < arguments.length && i < 10; i++) a.push(summarize(arguments[i]));
            rec.s.push(a);
          }
          try { return fn.apply(this, arguments); }
          catch (e) {
            if (log.errors.length < 100) log.errors.push(key + ' @' + t() + ': ' + (e && e.message));
            throw e;
          }
        };
      }
    }
  }
  function wrapExports(result) {
    let ex = null;
    try {
      ex = (result && result.instance && result.instance.exports) || (result && result.exports) || null;
    } catch (e) { ex = null; }
    if (!ex || typeof ex !== 'object') return;
    let total = 0;
    for (const k of Object.keys(ex)) {
      total++;
      let fn = ex[k];
      if (typeof fn !== 'function') continue;
      let rec = log.exports[k];
      if (!rec) {
        rec = log.exports[k] = { n: 0, created: t(), first: null, s: [] };
        log.orderExports.push(k);
      }
      try {
        Object.defineProperty(ex, k, {
          configurable: true, enumerable: true, writable: true,
          value: function () {
            if (rec.n++ === 0) rec.first = t();
            if (rec.s.length < 4) {
              const a = [];
              for (let i = 0; i < arguments.length && i < 8; i++) a.push(summarize(arguments[i]));
              rec.s.push(a);
            }
            return fn.apply(this, arguments);
          }
        });
      } catch (e) {
        // Emscripten's exports are non-configurable getters, so most of them
        // cannot be wrapped.  That is expected, not an engine failure: keep it
        // out of `errors` (which means page/engine faults) and count it.
        if (log.wrapFailed.length < 400) log.wrapFailed.push(k);
      }
    }
    log.exportCount = total;
  }
  function instrumentWasm() {
    const oi = WebAssembly.instantiate;
    WebAssembly.instantiate = function (buf, imports) {
      log.wasm.push({ kind: 'instantiate', t: t(), imports: !!imports, bytes: (buf && buf.byteLength) || 0 });
      wrapImports(imports, 'instantiate');
      const p = oi.apply(this, arguments);
      if (p && typeof p.then === 'function') {
        return p.then(
          (r) => { wrapExports(r); return r; },
          (e) => { log.errors.push('instantiate reject @' + t() + ': ' + (e && e.message)); throw e; }
        );
      }
      wrapExports(p);
      return p;
    };
    const ois = WebAssembly.instantiateStreaming;
    WebAssembly.instantiateStreaming = function (res, imports) {
      log.wasm.push({ kind: 'instantiateStreaming', t: t(), imports: !!imports, url: (res && res.url) || '' });
      wrapImports(imports, 'instantiateStreaming');
      const p = ois.apply(this, arguments);
      if (p && typeof p.then === 'function') {
        return p.then(
          (r) => { wrapExports(r); return r; },
          (e) => { log.errors.push('instantiateStreaming reject @' + t() + ': ' + (e && e.message)); throw e; }
        );
      }
      return p;
    };
    const OI = WebAssembly.Instance;
    WebAssembly.Instance = function (mod, imports) {
      log.wasm.push({ kind: 'new Instance', t: t(), imports: !!imports });
      wrapImports(imports, 'Instance');
      const inst = new OI(mod, imports);
      wrapExports(inst);
      return inst;
    };
    const oc = WebAssembly.compile;
    WebAssembly.compile = function (buf) {
      log.wasm.push({ kind: 'compile', t: t(), bytes: (buf && buf.byteLength) || 0 });
      return oc.apply(this, arguments);
    };
    const ocs = WebAssembly.compileStreaming;
    WebAssembly.compileStreaming = function (res) {
      log.wasm.push({ kind: 'compileStreaming', t: t(), url: (res && res.url) || '' });
      return ocs.apply(this, arguments);
    };
  }
  instrumentWasm();
  try {
    const OWS = G.WebSocket;
    G.WebSocket = new Proxy(OWS, {
      construct(target, args) {
        log.ws.push({ t: t(), url: String(args[0]).slice(0, 220) });
        return new target(...args);
      }
    });
  } catch (e) {}
  try {
    const OWT = G.WebTransport;
    if (OWT) {
      G.WebTransport = new Proxy(OWT, {
        construct(target, args) {
          log.wt.push({ t: t(), url: String(args[0]).slice(0, 240) });
          return new target(...args);
        }
      });
    }
  } catch (e) {}
  try {
    const of = G.fetch;
    G.fetch = function (input, init) {
      const u = (typeof input === 'string') ? input : ((input && input.url) || '');
      if (log.http.length < 500) log.http.push({ t: t(), url: String(u).slice(0, 240) });
      return of.apply(this, arguments);
    };
  } catch (e) {}
  try {
    const oc = console;
    for (const k of ['log', 'warn', 'error', 'info', 'debug']) {
      const of = oc[k].bind(oc);
      oc[k] = function () {
        let line = '';
        try {
          line = Array.prototype.map.call(arguments, (a) => {
            if (typeof a === 'string') return a;
            if (a instanceof Error) return a.message;
            try { return JSON.stringify(a).slice(0, 300); } catch (e) { return String(a); }
          }).join(' ');
        } catch (e) { line = '<unformatable>'; }
        if (log.console.length < 1000) log.console.push({ t: t(), k: k, line: line.slice(0, 500) });
        return of.apply(this, arguments);
      };
    }
  } catch (e) {}
  // A worker has no `window`, so guard: the same injection must run in an
  // `em-pthread` realm, where the engine's network thread lives.
  if (typeof G.addEventListener === 'function') {
    G.addEventListener('error', (e) => {
      if (log.errors.length < 100) log.errors.push('window.error @' + t() + ': ' + (e.message || e.type));
    });
    G.addEventListener('unhandledrejection', (e) => {
      if (log.errors.length < 100) {
        const r = e && e.reason;
        log.errors.push('unhandledrejection @' + t() + ': ' + (r && r.message ? r.message : String(r)).slice(0, 200));
      }
    });
  }
})();
"""


class CDP:
    """Tiny CDP client: one websocket, futures for ids, events to a callback."""

    def __init__(self, ws, on_event):
        self.ws = ws
        self.on_event = on_event
        self.next_id = 1
        self.waiting = {}
        self.task = None
        self.closed = False

    def start(self):
        self.task = asyncio.get_running_loop().create_task(self._recv())

    async def _recv(self):
        try:
            async for raw in self.ws:
                msg = json.loads(raw)
                if "id" in msg:
                    fut = self.waiting.pop(msg["id"], None)
                    if fut and not fut.done():
                        fut.set_result(msg)
                else:
                    try:
                        await self.on_event(msg.get("sessionId"), msg.get("method"), msg.get("params") or {})
                    except Exception as exc:  # never let a handler kill the loop
                        print("[cdp] event handler error:", exc, file=sys.stderr)
        except Exception as exc:
            self.closed = True
            print("[cdp] recv closed:", exc, file=sys.stderr)

    async def send(self, method, params=None, session=None):
        mid = self.next_id
        self.next_id += 1
        fut = asyncio.get_running_loop().create_future()
        self.waiting[mid] = fut
        msg = {"id": mid, "method": method}
        if params is not None:
            msg["params"] = params
        if session:
            msg["sessionId"] = session
        await self.ws.send(json.dumps(msg))
        return await asyncio.wait_for(fut, 20)


def json_url(url, timeout=30.0):
    end = time.time() + timeout
    last = None
    while time.time() < end:
        try:
            with urllib.request.urlopen(url, timeout=2) as r:
                return json.load(r)
        except Exception as exc:
            last = exc
            time.sleep(0.25)
    raise SystemExit("no CDP endpoint at %s: %s" % (url, last))


def is_listening(port):
    try:
        with urllib.request.urlopen("http://127.0.0.1:%d/json/version" % port, timeout=1) as r:
            r.read(1)
        return True
    except Exception:
        return False


def pick_page(port):
    targets = json_url("http://127.0.0.1:%d/json/list" % port, 10)
    pages = [t for t in targets if t.get("type") == "page"]
    for t in pages:
        if t.get("url", "").startswith("about:"):
            return t
    if pages:
        return pages[0]
    raise SystemExit("no page target: %s" % json.dumps(targets)[:400])


# The `.ROBLOSECURITY` value itself starts with `_|WARNING:-DO-NOT-SHARE-THIS...`:
# Roblox puts the warning inside the cookie value.  The host sends the whole
# file contents as the cookie (measured 200 on /v1/users/authenticated), so the
# CDP harness must use the same string, only with line breaks and surrounding
# spaces removed.
def read_cookie(path):
    with open(os.path.expanduser(path), "r", encoding="utf-8", errors="replace") as f:
        text = f.read()
    text = "".join(ch for ch in text if ch not in "\r\n").strip()
    if text.startswith(".ROBLOSECURITY="):
        text = text.split("=", 1)[1]
    if len(text) < 100:
        raise SystemExit("no .ROBLOSECURITY value in " + path)
    return text


# The page selects WebGPU (`W = renderer !== undefined ? renderer === "webgpu" : Ut()`)
# and does not fall back to WebGL: without an adapter it throws in `st()` and
# never instantiates the engine.  On Linux the adapter needs Chrome's Vulkan
# backend.  Measured 2026-12-03 on Chrome 158.0.8127.88 / Mesa 25.0.7 (Intel UHD
# 620 + llvmpipe): these three switches give a device with every feature the
# page asks for, including texture-compression-bc and -etc2.
WEBGPU_FLAGS = [
    "--enable-unsafe-webgpu",
    "--enable-features=Vulkan",
    "--disable-vulkan-surface",
]


def launch_chrome(args):
    argv = [
        args.chrome,
        "--remote-debugging-port=%d" % args.port,
        "--remote-allow-origins=*",
        "--user-data-dir=" + args.profile,
        "--no-first-run",
        "--no-default-browser-check",
        "--disable-features=Translate,MediaRouter,OptimizationHints,ChromeWhatsNewUI",
        "--window-size=1280,960",
        "--autoplay-policy=no-user-gesture-required",
        *WEBGPU_FLAGS,
        *args.chrome_arg,
        "about:blank",
    ]
    print("[cdp] launching:", " ".join(argv[:-1]))
    logf = open(args.chrome_log, "wb")
    return subprocess.Popen(argv, stdout=logf, stderr=logf, start_new_session=True)


class State:
    def __init__(self):
        self.reqs = {}
        self.sessions = {}
        self.tasks = []
        self.net = []
        self.ws_created = []
        self.ws_frames = []
        self.wt = []
        self.console = []
        self.errors = []
        self.targets = []
        self.nav = []

    def console_line(self, t, kind, line):
        self.console.append({"t": t, "k": kind, "line": line})
        print("[page %5.1fs %s] %s" % (t / 1000.0, kind, line[:300]))


def _done(task):
    if not task.cancelled():
        task.exception()  # retrieve it, so asyncio does not warn


def spawn(coro):
    """Run `coro` as a task and keep it referenced.

    Never `await cdp.send` inside the event callback: the callback runs in the
    task that reads the socket, so the reply to a nested send is never read and
    the send times out (measured 2026-12-03, both the gate's
    `Fetch.fulfillRequest` and every worker's `Runtime.enable`).
    """
    task = asyncio.get_running_loop().create_task(coro)
    task.add_done_callback(_done)
    return task


async def gate_answer(cdp, request_id, session):
    body = base64.b64encode(b'{"hasAccess":true}').decode()
    await cdp.send(
        "Fetch.fulfillRequest",
        {
            "requestId": request_id,
            "responseCode": 200,
            "responseHeaders": [
                {"name": "Content-Type", "value": "application/json"},
                {"name": "Access-Control-Allow-Origin", "value": "https://play.roblox.com"},
                {"name": "Access-Control-Allow-Credentials", "value": "true"},
                {"name": "Cache-Control", "value": "no-store"},
            ],
            "body": body,
        },
        session=session,
    )


async def gate_continue(cdp, request_id, session):
    await cdp.send("Fetch.continueRequest", {"requestId": request_id}, session=session)


async def attach_target(cdp, sid, waiting):
    """Enable Runtime and Network on an attached target.

    A worker's own HTTP is invisible to the page session: measured
    2026-12-03, the page target recorded 54 requests and none was `gamejoin`,
    so every attached target gets Network enabled.  Only a target that is
    actually waiting is resumed: `Runtime.runIfWaitingForDebugger` on an
    already-running worker never answers.
    """
    if waiting:
        try:
            await cdp.send("Runtime.runIfWaitingForDebugger", session=sid)
        except Exception as exc:
            print("[cdp] worker resume failed:", repr(exc), file=sys.stderr)
    try:
        await cdp.send("Runtime.enable", session=sid)
        await cdp.send("Network.enable", session=sid)
    except Exception as exc:
        print("[cdp] worker enable failed:", repr(exc), file=sys.stderr)
    try:
        await cdp.send(
            "Runtime.evaluate",
            {"expression": INSTRUMENT_JS, "awaitPromise": False},
            session=sid,
        )
    except Exception as exc:
        print("[cdp] worker instrument failed:", repr(exc), file=sys.stderr)


async def dump_rbxlog(cdp, args):
    """Write the page's `window.__rbxlog` to --rbxlog and return it.

    Called on every progress tick and once at the end, so a socket that drops
    mid-run keeps the record up to its last tick: measured 2026-12-03, the
    attach run answered the gate and joined (title "Crossroads") but its
    socket died with `1011 keepalive ping timeout` before the final dump, and
    the whole import record was lost with it.
    """
    res = await cdp.send(
        "Runtime.evaluate",
        {"expression": "JSON.stringify(globalThis.__rbxlog || null)", "returnByValue": True},
    )
    val = res.get("result", {}).get("result", {}).get("value")
    if not val:
        return None
    log = json.loads(val)
    with open(args.rbxlog, "w") as f:
        json.dump(log, f, indent=1)
    return log


JOIN_ISH = ("rna", "webtransport", "fetch", "join", "http", "websocket")


async def dump_workers(cdp, state, args):
    """Dump every attached worker realm's own `__rbxlog` to --workerlog.

    The engine's network thread is an `em-pthread` worker: its imports and its
    HTTP live in that realm, not the page's.  Measured 2026-12-03, the page
    realm reads `rbx_wasm_rna_connect_js` as 0 calls even on a joined client,
    while the join itself is a worker's `POST` to `gamejoin`.
    """
    out = {}
    for sid, info in list(state.sessions.items()):
        if not sid or info.get("type") != "worker":
            continue
        try:
            res = await cdp.send(
                "Runtime.evaluate",
                {"expression": "JSON.stringify(globalThis.__rbxlog || null)", "returnByValue": True},
                session=sid,
            )
        except Exception as exc:
            out[sid] = {"url": info.get("url"), "error": repr(exc)}
            continue
        val = res.get("result", {}).get("result", {}).get("value")
        if not val:
            continue
        try:
            log = json.loads(val)
        except Exception as exc:
            out[sid] = {"url": info.get("url"), "error": "json: %r" % (exc,)}
            continue
        imports = log.get("imports") or {}
        called = {k: r for k, r in imports.items() if r.get("n")}
        out[sid] = {"url": info.get("url"), "log": log,
                    "imports": len(imports), "called": len(called)}
        hits = sorted(k for k in called if any(p in k.lower() for p in JOIN_ISH))
        print("[workers] %-46s imports=%3d called=%3d %s" % (
            (info.get("url") or "")[-46:], len(imports), len(called),
            ("join-ish: " + ", ".join(hits[:8])) if hits else ""))
    with open(args.workerlog, "w") as f:
        json.dump(out, f, indent=1)
    print("[cdp] wrote", args.workerlog, "(%d realm(s))" % len(out))
    return out


async def dump_body(cdp, rec, session):
    """Read a join reply's body: the host has to answer the same JSON."""
    try:
        res = await cdp.send("Network.getResponseBody", {"requestId": rec["id"]}, session=session)
    except Exception as exc:
        rec["bodyError"] = repr(exc)
        return
    result = res.get("result") or {}
    body = result.get("body") or ""
    rec["body"] = body[:6000]
    rec["bodyBase64"] = bool(result.get("base64Encoded"))
    print("[cdp] body", (rec.get("url") or "")[-46:], len(body), "chars")


async def run(args):
    cookie = read_cookie(args.cookie_file)
    print("[cdp] cookie value: %d B" % len(cookie))

    if args.fresh and os.path.isdir(args.profile):
        shutil.rmtree(args.profile, ignore_errors=True)

    if args.attach:
        if not is_listening(args.port):
            raise SystemExit("nothing is listening on port %d to attach to" % args.port)
        print("[cdp] attaching to the Chrome already on port %d" % args.port)
        proc = None
    else:
        if is_listening(args.port):
            raise SystemExit(
                "a Chrome is already on port %d; pass --attach or another --port" % args.port
            )
        proc = launch_chrome(args)
    state = State()
    started = time.time()
    log = None

    try:
        ver = await asyncio.to_thread(
            json_url, "http://127.0.0.1:%d/json/version" % args.port, 30
        )
        print("[cdp] browser:", ver.get("Browser"))
        page = await asyncio.to_thread(pick_page, args.port)
        print("[cdp] page target:", page.get("url"))

        # `ping_interval=None`: measured 2026-12-03, a Chrome busy with the
        # engine misses a keepalive pong and the run dies with `1011 keepalive
        # ping timeout` before its final dump, while the page itself keeps
        # running and joining.
        async with websockets.connect(
            page["webSocketDebuggerUrl"],
            max_size=128 * 1024 * 1024,
            open_timeout=20,
            ping_interval=None,
        ) as ws:

            async def on_event(session, method, params):
                if method == "Fetch.requestPaused":
                    url = params.get("request", {}).get("url", "")
                    if "guac-v2/v1/playtest-access" in url:
                        print("[cdp] answering gate:", url[:120])
                        state.tasks.append(spawn(gate_answer(cdp, params["requestId"], session)))
                    else:
                        state.tasks.append(spawn(gate_continue(cdp, params["requestId"], session)))
                    return
                if method == "Target.attachedToTarget":
                    info = params.get("targetInfo", {})
                    sid = params.get("sessionId")
                    state.targets.append({"type": info.get("type"), "url": info.get("url")})
                    state.sessions[sid] = {"type": info.get("type"), "url": info.get("url")}
                    print("[cdp] attached target:", info.get("type"), (info.get("url") or "")[:120])
                    state.tasks.append(
                        spawn(attach_target(cdp, sid, bool(params.get("waitingForDebugger"))))
                    )
                    return
                if method == "Network.requestWillBeSent":
                    req = params.get("request", {})
                    tgt = state.sessions.get(session) or {}
                    rec = {
                        "id": params.get("requestId"),
                        "session": session,
                        "target": tgt.get("type", "page" if session is None else "?"),
                        "url": req.get("url", ""),
                        "method": req.get("method"),
                        "postData": (req.get("postData") or "")[:2000],
                        "type": params.get("type"),
                        "t": int((time.time() - started) * 1000),
                    }
                    # Request ids are only unique per session.
                    state.reqs[(session or "", rec["id"])] = rec
                    state.net.append(rec)
                    return
                if method == "Network.responseReceived":
                    rec = state.reqs.get((session or "", params.get("requestId")))
                    if rec:
                        resp = params.get("response", {})
                        rec["status"] = resp.get("status")
                        rec["mime"] = resp.get("mimeType")
                    return
                if method == "Network.loadingFinished":
                    rec = state.reqs.get((session or "", params.get("requestId")))
                    if rec:
                        rec["bytes"] = params.get("encodedDataLength")
                        if "join-game" in (rec.get("url") or ""):
                            state.tasks.append(spawn(dump_body(cdp, rec, session)))
                    return
                if method == "Network.webSocketCreated":
                    state.ws_created.append({"url": params.get("url", ""), "session": session})
                    print(
                        "[cdp] websocket:",
                        (params.get("url") or "")[:160],
                        "from", "page" if session is None else "worker",
                    )
                    return
                if method in ("Network.webSocketFrameSent", "Network.webSocketFrameReceived"):
                    if len(state.ws_frames) < 200:
                        state.ws_frames.append(
                            {
                                "dir": method.endswith("Sent") and "sent" or "recv",
                                "op": params.get("response", {}).get("opcode"),
                                "data": (params.get("response", {}).get("payloadData") or "")[:400],
                            }
                        )
                    return
                if method in ("Network.webTransportCreated", "Network.webTransportConnectionEstablished"):
                    state.wt.append({"method": method, "session": session, "params": params})
                    print("[cdp]", method, (params.get("url") or "")[:160])
                    return
                if method == "Page.frameNavigated":
                    fr = params.get("frame", {})
                    if not fr.get("parentId"):
                        state.nav.append(fr.get("url", ""))
                        print("[cdp] navigated:", (fr.get("url") or "")[:200])
                    return
                if method == "Runtime.consoleAPICalled":
                    args_ = params.get("args", [])
                    parts = []
                    for a in args_:
                        if "value" in a:
                            parts.append(str(a["value"]))
                        elif "description" in a:
                            parts.append(str(a["description"]))
                        else:
                            parts.append(a.get("type", "?"))
                    state.console_line(
                        int((time.time() - started) * 1000),
                        params.get("type", "log"),
                        " ".join(parts)[:500],
                    )
                    return
                if method == "Runtime.exceptionThrown":
                    det = params.get("exceptionDetails", {})
                    text = det.get("text") or ""
                    exc = det.get("exception", {})
                    if exc.get("description"):
                        text = exc["description"]
                    state.errors.append(text)
                    print("[page ERR]", text[:300], file=sys.stderr)
                    return

            cdp = CDP(ws, on_event)
            cdp.start()

            await cdp.send("Page.enable")
            await cdp.send("Runtime.enable")
            await cdp.send("Network.enable")
            setc = await cdp.send(
                "Network.setCookie",
                {
                    "name": ".ROBLOSECURITY",
                    "value": cookie,
                    "domain": ".roblox.com",
                    "path": "/",
                    "secure": True,
                    "httpOnly": True,
                    "sameSite": "Lax",
                },
            )
            print("[cdp] setCookie:", json.dumps(setc.get("result", setc))[:200])

            await cdp.send(
                "Page.addScriptToEvaluateOnNewDocument",
                {"source": INSTRUMENT_JS},
            )
            await cdp.send(
                "Fetch.enable",
                {
                    "patterns": [
                        {
                            "urlPattern": "https://apis.roblox.com/guac-v2/v1/playtest-access/*",
                            "requestStage": "Request",
                        }
                    ]
                },
            )
            await cdp.send(
                "Target.setAutoAttach",
                # `waitForDebuggerOnStart: False`: measured 2026-12-03, a worker
                # paused at start does not answer `Runtime.enable` (20 s
                # timeout) and the socket then closes with `1011`, taking the
                # whole run with it.  Workers start on their own; Network is
                # enabled on each as it attaches.
                {"autoAttach": True, "waitForDebuggerOnStart": False, "flatten": True},
            )
            await cdp.send("Page.navigate", {"url": args.url})

            end = time.time() + args.duration
            last_report = 0.0
            while time.time() < end:
                await asyncio.sleep(0.5)
                if time.time() - last_report >= 10:
                    last_report = time.time()
                    try:
                        st = await cdp.send(
                            "Runtime.evaluate",
                            {
                                "expression": (
                                    "JSON.stringify({t: Math.round(performance.now()),"
                                    " href: location.href, title: document.title,"
                                    " imports: Object.keys(window.__rbxlog ? window.__rbxlog.imports : {}).length,"
                                    " exports: Object.keys(window.__rbxlog ? window.__rbxlog.exports : {}).length,"
                                    " ws: window.__rbxlog ? window.__rbxlog.ws.length : 0,"
                                    " wt: window.__rbxlog ? window.__rbxlog.wt.length : 0})"
                                ),
                                "returnByValue": True,
                            },
                        )
                        val = st.get("result", {}).get("result", {}).get("value")
                        if val:
                            print("[progress %3ds]" % int(time.time() - started), val[:400])
                    except Exception as exc:
                        print("[progress] evaluate failed:", exc, file=sys.stderr)
                    try:
                        await dump_rbxlog(cdp, args)
                    except Exception as exc:
                        print("[progress] rbxlog dump failed:", exc, file=sys.stderr)

            log = None
            try:
                log = await dump_rbxlog(cdp, args)
            except Exception as exc:
                print("[cdp] log dump failed:", exc, file=sys.stderr)
            try:
                await dump_workers(cdp, state, args)
            except Exception as exc:
                print("[cdp] worker dump failed:", exc, file=sys.stderr)

            try:
                loc = await cdp.send(
                    "Runtime.evaluate",
                    {"expression": "location.href", "returnByValue": True},
                )
                print("[cdp] final url:", loc.get("result", {}).get("result", {}).get("value"))
            except Exception:
                pass

            try:
                shot = await cdp.send(
                    "Page.captureScreenshot", {"format": "png", "captureBeyondViewport": False}
                )
                data = shot.get("result", {}).get("data")
                if data:
                    with open(args.png, "wb") as f:
                        f.write(base64.b64decode(data))
                    print("[cdp] screenshot:", args.png)
            except Exception as exc:
                print("[cdp] screenshot failed:", exc, file=sys.stderr)

    finally:
        with open(args.out, "w") as f:
            json.dump(state.net, f, indent=1)
        with open(args.net, "w") as f:
            json.dump(
                {
                    "net": state.net,
                    "ws_created": state.ws_created,
                    "ws_frames": state.ws_frames,
                    "webtransport": state.wt,
                    "targets": state.targets,
                    "navigations": state.nav,
                },
                f,
                indent=1,
            )
        with open(args.console_log, "w") as f:
            for line in state.console:
                f.write("%8.1fs %-6s %s\n" % (line["t"] / 1000.0, line["k"], line["line"]))
            for err in state.errors:
                f.write("ERROR %s\n" % err.replace("\n", " | ")[:800])
        print("[cdp] wrote", args.net, args.console_log)
        if log is not None:
            with open(args.rbxlog, "w") as f:
                json.dump(log, f, indent=1)
            print("[cdp] wrote", args.rbxlog)
        if proc is not None and not (args.keep or args.attach):
            proc.terminate()
            try:
                proc.wait(timeout=10)
            except Exception:
                proc.kill()
            subprocess.run(["pkill", "-f", args.profile], check=False)
        elif proc is not None:
            print("[cdp] leaving Chrome running (pid %d)" % proc.pid)


def summarize(args):
    try:
        with open(args.rbxlog) as f:
            log = json.load(f)
    except Exception:
        print("[summary] no rbxlog")
        return
    imp = log.get("imports", {})
    exp = log.get("exports", {})
    print("\n=== imports called (%d unique) ===" % len(imp))
    for key in log.get("order", []):
        rec = imp.get(key, {})
        print("  %6d  %-52s first=%-6sms %s" % (
            rec.get("n", 0), key, rec.get("first"),
            json.dumps(rec.get("s", []))[:220]))
    print("\n=== exports called (%d unique of %s) ===" % (len(exp), log.get("exportCount")))
    order = sorted(log.get("orderExports", []), key=lambda k: exp.get(k, {}).get("n", 0), reverse=True)
    for key in order:
        rec = exp.get(key, {})
        print("  %6d  %-52s first=%-6sms %s" % (
            rec.get("n", 0), key, rec.get("first"),
            json.dumps(rec.get("s", []))[:220]))
    print("\n=== wasm loads ===")
    for w in log.get("wasm", []):
        print(" ", json.dumps(w)[:200])
    print("\n=== ws / wt ===")
    for w in log.get("ws", []):
        print("  ws", json.dumps(w)[:200])
    for w in log.get("wt", []):
        print("  wt", json.dumps(w)[:200])
    print("\n=== errors ===")
    for e in log.get("errors", []):
        print(" ", e[:400])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--chrome", default="google-chrome")
    ap.add_argument("--port", type=int, default=9222)
    ap.add_argument("--profile", default="/tmp/cdp-profile")
    ap.add_argument("--cookie-file", default="~/mizg.txt")
    ap.add_argument("--place-id", default="1818")
    ap.add_argument("--url", default=None)
    ap.add_argument("--duration", type=float, default=100.0)
    ap.add_argument(
        "--fresh",
        action="store_true",
        help="delete the profile first; the default keeps it so a login and a loaded extension survive",
    )
    ap.add_argument("--keep", action="store_true", help="leave the launched Chrome running")
    ap.add_argument(
        "--attach",
        action="store_true",
        help="drive the Chrome already listening on --port and leave it running",
    )
    ap.add_argument(
        "--chrome-arg",
        action="append",
        default=[],
        metavar="SWITCH",
        help="extra Chrome switch, repeatable (e.g. --chrome-arg=--use-angle=vulkan)",
    )
    ap.add_argument("--out", default="/tmp/cdp-net.json")
    ap.add_argument("--net", default="/tmp/cdp-net.json")
    ap.add_argument("--rbxlog", default="/tmp/cdp-rbxlog.json")
    ap.add_argument("--workerlog", default="/tmp/cdp-workers.json")
    ap.add_argument("--console-log", default="/tmp/cdp-console.log")
    ap.add_argument("--chrome-log", default="/tmp/cdp-chrome.log")
    ap.add_argument("--png", default="/tmp/cdp-final.png")
    args = ap.parse_args()
    if not args.url:
        args.url = (
            "https://play.roblox.com/games/start?placeId=%s" % args.place_id
        )
    print("[cdp] url:", args.url)
    asyncio.run(run(args))
    summarize(args)


if __name__ == "__main__":
    main()
