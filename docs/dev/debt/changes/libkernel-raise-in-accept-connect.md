# libkernel

## add Functional

- [accept and connect](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) keep waiting after a handler raised with `sceKernelRaiseException` has run on Windows. FreeBSD 11.4 fails an interrupted `connect` with `EINTR` and completes the connection in the background, and restarts or fails an interrupted `accept` depending on `SA_RESTART`; what a console does for an exception handler is not measured. The handler runs within 10 ms, a host choice. If the handler ends the thread inside a `connect`, the host socket stays non-blocking
