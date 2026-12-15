# libSceNet

## add Functional

- [sceNetSend, sceNetSendto and sceNetSendmsg](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - unmeasured on a console: a send without an address on an unconnected datagram socket reports `EDESTADDRREQ`, as FreeBSD 11.4's [`sosend_dgram`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_socket.c#L1098-L1120) does, where Winsock answers `WSAENOTCONN`, and a stream send on a connection the peer closed or reset reports `EPIPE`, as [`sosend_generic`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_socket.c#L1260-L1269) reports it before the pending error, where Winsock answers `WSAECONNABORTED` or `WSAECONNRESET` and Linux answers `ECONNRESET` once after a reset. libkernel's `send` maps both the same way; Linux already answers the first.
