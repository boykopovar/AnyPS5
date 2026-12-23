# libSceNet

## add Functional

- [sceNetRecv, sceNetRecvfrom and sceNetRecvmsg](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) of length 0 on a datagram socket with nothing queued and no pending error return 0 at once on Windows and Linux, also when the socket blocks, with no sender address, as libkernel's `recv` does after FreeBSD 11.4's [`soreceive_dgram`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c#L2189-L2203); the hosts would wait for a datagram, or fail a non-blocking receive with `EAGAIN`. A datagram that arrives after the check stays queued. macOS still asks the host. Not measured on a console.
