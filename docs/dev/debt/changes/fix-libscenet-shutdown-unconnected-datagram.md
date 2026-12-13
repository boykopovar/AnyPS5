# libSceNet

## add Functional

- [sceNetShutdown](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) on a datagram socket that is not connected - unmeasured on a console: it shuts the sides it was asked to and fails with `ENOTCONN`, as FreeBSD 11.4's [`soshutdown`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c#L2352-L2383) does and as libkernel's `shutdown` does. Winsock shuts a bound socket of this kind and reports success, which the call returned before. Whether a receive already waiting on such a socket ends on macOS was not checked.
