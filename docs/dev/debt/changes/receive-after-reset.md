# libkernel

## add Functional

- [Receives after a connection reset on Windows](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel, libSceNet) - bytes that lay unread when the peer's reset arrived are lost and the next receive fails with `ECONNRESET`, because Winsock drops them, where FreeBSD 11.4's [`soreceive_generic`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c#L1540-L1556) hands them out first and reports the reset afterwards. Every reset is reported as `ECONNRESET`, also where FreeBSD would give `ETIMEDOUT` and Winsock `WSAECONNABORTED`. Not measured on a console

# libSceNet

## add Functional

- [Receives after a connection reset on Linux](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet, libkernel) - the reset is lost in three cases where FreeBSD 14.4 still reports `ECONNRESET` once: after a `MSG_PEEK` receive that already returned it (the next receive and `SO_ERROR` give 0); after a send to a peer that had closed (Linux keeps `EPIPE` for the next send, and a receive gives 0); and, in libSceNet only, behind a `MSG_WAITALL` receive that returned the bytes before the reset, because its attempt at the rest takes the error. Not measured on a console or on macOS
