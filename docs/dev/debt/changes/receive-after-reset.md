# libkernel

## add Functional

- [Receives after a connection reset on Windows](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel, libSceNet) - bytes that lay unread when the peer's reset arrived are lost and the next receive fails with `ECONNRESET`, because Winsock drops them, where FreeBSD 11.4's [`soreceive_generic`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c#L1540-L1556) hands them out first and reports the reset afterwards. Every reset is reported as `ECONNRESET`, also where FreeBSD would give `ETIMEDOUT` and Winsock `WSAECONNABORTED`. Not measured on a console

# libSceNet

## add Functional

- [Receives after a connection reset on Linux](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet, libkernel) - the reset is not found again once the title has shut its own sending side or for a socket received in an `SCM_RIGHTS` message after its sender closed it: a `MSG_PEEK` receive that returns `ECONNRESET` takes the error, in libSceNet also a `MSG_WAITALL` receive that returns bytes, and the next receive and `SO_ERROR` give 0, where FreeBSD 14.4 reports it once more. `TCP_INFO` shows the same closed state for a reset and for an orderly end, and such a received socket does not know what its sender shut or reported. Before that a reset is found again by this state, so a connection that ended with `ETIMEDOUT` is reported as `ECONNRESET` when a peek or such a `MSG_WAITALL` receive met the error first, or when a second thread asks between the moment the first one takes the error and the moment it is noted. macOS has no such check and still loses the reset after a peek, a send or a `MSG_WAITALL` receive in libSceNet. Not measured on a console or on macOS
