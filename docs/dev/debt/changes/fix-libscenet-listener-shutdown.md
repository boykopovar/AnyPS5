# libSceNet

## add Functional

- [sceNetShutdown and sceNetAccept](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) on a listening socket - unmeasured on a console. Shutting the read side keeps the listener and fails with `ENOTCONN`. A blocking `sceNetAccept` then returns the connections already queued, and after that fails with `ECONNABORTED`; a non-blocking one fails with `EAGAIN`. This follows FreeBSD 11.4's [`soshutdown`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c#L2352-L2383) and [`kern_accept4`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_syscalls.c#L383-L392). On Linux the host shutdown also closes the listener, so queued connections are lost and new ones are refused. Still missing: the closed listen state after a write-only shutdown, read readiness of a shut listener in poll and epoll, and libkernel's `accept`, whose blocking host call keeps waiting. macOS was not checked.
