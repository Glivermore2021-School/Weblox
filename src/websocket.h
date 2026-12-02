#ifndef WEBLOX_WEBSOCKET_H
#define WEBLOX_WEBSOCKET_H

// Drive handshakes and deliver received frames.  Called once per host frame.
void weblox_websocket_pump(void);

#endif
