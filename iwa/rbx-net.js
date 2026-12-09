// rbx-net.js — standard-browser Roblox REST routing through Epoxy/Wisp.
(() => {
  if (globalThis.__rbxNet) return;
  globalThis.__rbxNet = 1;

  const base = location.origin;
  const DIRECT = new Set([
    "clientsettings.roblox.com",
    "clientsettingscdn.roblox.com",
    "contentdelivery.roblox.com"
  ]);

  function hostOf(url) {
    try { return new URL(url, base).hostname; } catch (_) { return ""; }
  }

  function isRoblox(url) {
    const host = hostOf(url);
    if (DIRECT.has(host)) return false;
    return host === "roblox.com" || host.endsWith(".roblox.com") || host === "rbxcdn.com" || host.endsWith(".rbxcdn.com");
  }

  const origFetch = globalThis.fetch.bind(globalThis);
  let joinReply = null;

  function setJoinReply(reply) {
    joinReply = reply && reply.joinScript ? reply : null;
  }

  function joinAnswer(url, init) {
    if (!joinReply) return null;
    if (String(url).split("?")[0] !== "https://gamejoin.roblox.com/v1/join-game") return null;
    if (String(init?.method || "GET").toUpperCase() !== "POST") return null;
    let want = null;
    try { want = JSON.parse(init?.body || "{}").placeId; } catch (_) { return null; }
    if (want != null && Number(want) !== Number(joinReply.joinScript.PlaceId)) return null;
    const bytes = new TextEncoder().encode(JSON.stringify(joinReply));
    let binary = "";
    for (let i = 0; i < bytes.length; i += 0x8000) binary += String.fromCharCode.apply(null, bytes.subarray(i, i + 0x8000));
    return new Response(binary ? Uint8Array.from(atob(btoa(binary)), c => c.charCodeAt(0)) : null, {
      status: 200,
      headers: { "content-type": "application/json" }
    });
  }

  async function epoxyRequest(url, init) {
    const epoxyFetch = globalThis.__epoxyFetch;
    if (!epoxyFetch) throw new Error("Epoxy fetch is not initialized");
    return epoxyFetch(url, init);
  }

  globalThis.fetch = async function(input, init) {
    const url = typeof input === "string" ? input : input?.url;
    if (!url) return origFetch(input, init);
    const href = new URL(url, base).href;

    if (/^https:\/\/clientsettings(cdn)?\.roblox\.com\/v2\/settings\/application\/WebClientApp/.test(href)) {
      const response = await epoxyRequest(href, { ...(init || {}), credentials: "omit" });
      let documentJson;
      try { documentJson = await response.json(); } catch (_) { return response; }
      if (documentJson.applicationSettings) {
        documentJson.applicationSettings.FFlagUseRbxTransportClient3 = "False";
        documentJson.applicationSettings.FFlagUseRbxTransportServer = "False";
      }
      return new Response(JSON.stringify(documentJson), {
        status: response.status,
        headers: { "content-type": "application/json" }
      });
    }

    const local = joinAnswer(href, init);
    if (local) return local;

    if (!isRoblox(href)) {
      if (DIRECT.has(hostOf(href))) {
        return origFetch(href, { ...(init || {}), credentials: "omit", mode: "cors" });
      }
      return origFetch(input, init);
    }

    return epoxyRequest(href, init);
  };

  const OrigXHR = globalThis.XMLHttpRequest;
  if (OrigXHR) {
    class EpoxyXHR extends OrigXHR {
      open(method, url, ...rest) {
        this._epoxyUrl = new URL(url, base).href;
        this._epoxyEnabled = isRoblox(this._epoxyUrl);
        if (!this._epoxyEnabled) return super.open(method, this._epoxyUrl, ...rest);
        this._epoxyMethod = method;
        this.readyState = 1;
        queueMicrotask(() => this.onreadystatechange?.(new Event("readystatechange")));
      }

      send(body) {
        if (!this._epoxyEnabled) return super.send(body);
        epoxyRequest(this._epoxyUrl, {
          method: this._epoxyMethod || "GET",
          body: body == null ? undefined : body,
          credentials: "omit"
        }).then(async response => {
          const bytes = new Uint8Array(await response.arrayBuffer());
          Object.defineProperties(this, {
            readyState: { value: 4, configurable: true },
            status: { value: response.status, configurable: true },
            responseURL: { value: response.url || this._epoxyUrl, configurable: true },
            response: { value: this.responseType === "arraybuffer" ? bytes.buffer : (this.responseType === "blob" ? new Blob([bytes]) : new TextDecoder().decode(bytes)), configurable: true }
          });
          this.onreadystatechange?.(new Event("readystatechange"));
          this.onload?.(new Event("load"));
        }).catch(error => this.onerror?.(error));
      }
    }
    globalThis.XMLHttpRequest = EpoxyXHR;
  }

  globalThis.__rbxNetSetJoin = setJoinReply;
})();
