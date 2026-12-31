# libSceHttp2

## add Functional

- [libSceHttp2 waits and sceKernelRaiseException](../../../core/libs/prx/libSceHttp2/Transport.cpp) (libSceHttp2) - what a PS5 returns from a call when a handler ran while it waited for DNS, connect, send, receive or `sceHttp2WaitAsync` is not measured; here the call goes on waiting. A handler that deletes the request of its own thread never returns, because a request stays locked while a handler runs inside its call; another thread that deletes the request, its template or its context waits until the handler returns
