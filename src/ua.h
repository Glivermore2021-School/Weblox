// One User-Agent policy for every host-originated request (libcurl fetch,
// WebSocket upgrade and the WebTransport CONNECT).  The browser supplies the
// UA for page fetch() calls, so the native host must do the same; the page's
// GameLaunch bundle additionally sets `rbx-user-agent` on the join request.
#ifndef WEBLOX_UA_H
#define WEBLOX_UA_H

// Chrome-shaped default, override with WC_USER_AGENT.
const char* weblox_user_agent(void);

// `Roblox/Web` default, override with WC_RBX_USER_AGENT.  Measured 2026-12-02:
// only `Roblox/Web` makes gamejoin allocate a real gameFqdn.
const char* weblox_rbx_user_agent(void);

#endif
