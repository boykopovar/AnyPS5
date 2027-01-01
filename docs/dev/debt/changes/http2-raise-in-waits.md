# libSceHttp2

## add Functional

- [libSceHttp2 waits and sceKernelRaiseException](../../../core/libs/prx/libSceHttp2/Transport.cpp) (libSceHttp2) - what a PS5 returns from a call when a handler ran while it waited for a free connection, DNS, connect, send, receive or `sceHttp2WaitAsync` is not measured; here the call goes on waiting. When the handler deletes the request of its own thread, the call ends with `0x817B1080` (aborted) after it. A request stays locked while a handler runs inside its call, so another thread that deletes the request, its template or its context waits until the handler returns; `sceHttp2WaitAsync` holds no such lock
