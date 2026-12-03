// play.roblox.com/games/start runs this check before it loads WebClient
// (chunk 955-af66d1a93044c2b1.js, function g):
//
//   fetch("https://apis.roblox.com/guac-v2/v1/playtest-access/" + placeId,
//         {credentials: "include"})
//
// and when the reply is not {"hasAccess":true} it calls
// window.location.replace("https://www.roblox.com/games/start?…&wasmRedirect=1")
// and stops — the engine never starts.  Answer that one request locally so the
// page takes its "playtester bypass" branch and keeps booting in place.
//
// MAIN world + document_start: the page's scripts are deferred, so this patch
// is in place before the chunk that calls fetch().
(() => {
  const PREFIX = "https://apis.roblox.com/guac-v2/v1/playtest-access/";
  const real = window.fetch;
  if (!real || real.__keepPlay) return;

  const patched = function (input, init) {
    let url = "";
    try {
      url = typeof input === "string" ? input : (input && input.url) || "";
    } catch {
      url = "";
    }
    if (url.startsWith(PREFIX)) {
      console.log("[keep-play] answered", url, "hasAccess=true");
      return Promise.resolve(
        new Response('{"hasAccess":true}', {
          status: 200,
          headers: { "content-type": "application/json" },
        }),
      );
    }
    return real.apply(this, arguments);
  };
  patched.__keepPlay = true;
  window.fetch = patched;
})();
