# libSceNet

## add Functional

- [sceNetSend, sceNetSendto and sceNetSendmsg](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) on Windows report a send without an address on an unconnected datagram socket as `EDESTADDRREQ`, where Winsock answers `WSAENOTCONN`, as FreeBSD 11.4's [`sosend_dgram`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_socket.c#L1098-L1120) does, and a stream send on a connection the peer closed or reset as `EPIPE`, where Winsock answers `WSAECONNABORTED` or `WSAECONNRESET`, as [`sosend_generic`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_socket.c#L1260-L1269) reports `EPIPE` before the pending error. libkernel's `send` maps both the same way. Not measured on a console.
