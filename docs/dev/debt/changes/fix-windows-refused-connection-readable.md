# libSceNet

## add Functional

- [poll and select on a stream that never connected](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet, libkernel) - on Linux `poll` and `select` report a `sceNetSocket` stream that neither connected nor listens as readable, and `poll` also as hung up, because the host's `poll` answers `POLLHUP` for it. FreeBSD 11.4's [`sopoll_generic`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c) reports nothing. libkernel's sockets and `sceNetEpollWait` already filter it
