# libSceHttp2

## change [libSceHttp2 WebSocket requests]

- [libSceHttp2 WebSocket requests](../../../core/libs/prx/libSceHttp2/Export.cpp) (libSceHttp2) - a connection the server accepts throws from `sceHttp2WaitAsync`: what a PS5 reports for a completed handshake and the message flags it passes are unknown. A synchronous send, a body and a URL without `//` throw too. Closes when: a PS5 payload records a successful handshake and the messages after it

## change [libSceHttp2 WebSocket ping settings]

- [libSceHttp2 WebSocket ping settings](../../../core/libs/prx/libSceHttp2/Export.cpp) - `sceHttp2WebSocketSetPingInterval` and `sceHttp2WebSocketSetPingTimeout` check their values as a PS5 does and drop them, since no WebSocket request gets past its connection

## add Functional

- [libSceHttp2 WebSocket failures](../../../core/libs/prx/libSceHttp2/Export.cpp) (libSceHttp2) - not measured on a WebSocket: the error callback runs before the completion is queued; TLS, timeout, abort (0x817B1080) and `APS5_NET_DISCONNECTED` (0x80431063) failures use the codes of the other asynchronous sends; a repeated send reports the same failure again; a deleted request reports none, and a delete does not wait for a callback already running. Closes when: measured on a PS5
- [libSceHttp2 WebSocket argument checks](../../../core/libs/prx/libSceHttp2/Export.cpp) (libSceHttp2) - not measured, read from the module (libSceHttp2.sprx, 13.40): the template is checked before the URL, a ping value before the request id, a send's flags, data size and async option are not checked before the connection check, and the scheme comparison ignores case. Closes when: measured on a PS5
