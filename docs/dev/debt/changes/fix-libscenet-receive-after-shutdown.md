# libSceNet

## add Functional

- [sceNetRecv, sceNetRecvfrom and sceNetRecvmsg](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) after a `sceNetShutdown` of the receive side return 0 with no sender address, as libkernel's `recv` does and as FreeBSD 11.4's [`soreceive_generic`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c#L1556-L1562) and [`soreceive_dgram`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c#L2199-L2203) do once the socket can receive no more. On Windows the host answers `WSAESHUTDOWN` (which would reach the guest as `EPIPE`) and it is taken as 0. Linux returns data that arrived before the shutdown first, where FreeBSD's `sorflush` discards it, and on Windows data that arrives after it resets the connection. A receive after `sceNetSocketAbort` still fails. Not measured on a console.
