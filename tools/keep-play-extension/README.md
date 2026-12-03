# Keep Play on play.roblox.com

A deliberately small Chrome extension (MV3, no build step, no dependencies) that
stops `play.roblox.com` from sending the browser back to `www.roblox.com`.

## Load it

1. Open `chrome://extensions`.
2. Turn on **Developer mode**.
3. **Load unpacked** → pick this directory (`tools/keep-play-extension`).
4. Open `https://play.roblox.com/games/start?placeId=1818` (or click a "Play in
   browser" link) and keep DevTools open.

If it works, the console shows `[keep-play] answered … hasAccess=true` and the
page keeps the "Joining experience" overlay instead of leaving the origin.
If it still bounces, the log line is absent and something else redirected.

## What it does

Two pieces, both measured against the live page on 2026-12-03:

| File | Job |
| --- | --- |
| `keep-play.js` | MAIN-world content script at `document_start`; answers the page's `guac-v2/v1/playtest-access` `fetch` with `{"hasAccess":true}` |
| `rules.json` | one `declarativeNetRequest` rule: the bare `https://play.roblox.com/` root is redirected to `/games/start?placeId=1818` instead of its server-side 302 to `www.roblox.com/` |

The page itself is still served: `GET https://play.roblox.com/games/start?placeId=1818`
is **HTTP 200, 4,623 B** (a Next.js shell with the loading overlay). The redirect
is client-side, in chunk
`/58233e5042d5f9285b4970b4c11b217a60cf7cd7/_next/static/chunks/955-af66d1a93044c2b1.js`
(**HTTP 200, 116,082 B**):

```js
fetch("https://apis.roblox.com/guac-v2/v1/playtest-access/" + placeId,
      {credentials: "include"})
// not {"hasAccess":true} → window.location.replace(
//   "https://www.roblox.com/games/start?" + query + "&wasmRedirect=1")
```

and it `return`s after that, so blocking the `www.roblox.com` navigation alone
would leave the page with no client at all — the access answer has to be fixed,
not the navigation. On the success branch the page logs
`WasmPlay_PlaytesterBypass` and only then appends `WasmLoader.js`, which is where
the engine is loaded from.

Also measured: `GET https://play.roblox.com/` is **302 → `https://www.roblox.com/`**
(CloudFront), and `GET https://play.roblox.com/games/1818` is **404** — only the
`/games/start?placeId=…` path exists.

## Limits

- The access answer is faked: the page believes the account is in the playtest
  programme. That is the point, but a server-side gate in `/v1/join-game` would
  still be the server's decision — this extension does not change that reply.
- `rule 1` hardcodes place `1818` for the bare root only; edit `rules.json` for a
  different default place, then press **Reload** on the extension card.
- `world: "MAIN"` content scripts need Chrome 111+.
- Verified by the user on 2026-12-03: loaded unpacked, the web page **joined the
  experience** with nothing else changed. No agent has run it — it was written
  from the measured page and chunk and syntax-checked here.
