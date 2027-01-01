# libkernel

## add Functional

- [Receives after a connection reset](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel, libSceNet) - on Windows, bytes that lay unread when the peer's reset arrived are lost and the next receive fails with `ECONNRESET`, because Winsock drops them, where FreeBSD 11.4's [`soreceive_generic`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c#L1540-L1556) hands them out first and reports the reset afterwards. Every reset is reported as `ECONNRESET`, also where FreeBSD would give `ETIMEDOUT` and Winsock `WSAECONNABORTED`. Not measured on a console
