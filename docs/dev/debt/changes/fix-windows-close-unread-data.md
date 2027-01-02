# libkernel

## add Functional

- [close on a TCP socket with unread data](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) - Linux resets the connection, `sceNetSocketClose` included, where FreeBSD 11.4's [`tcp_disconnect`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/netinet/tcp_usrreq.c#L1999-L2026) discards the data and ends the connection in order; the Linux side is read from its `tcp_close`, not run. On Windows the data is discarded first, as on FreeBSD; `shutdown(SHUT_RD)` and `shutdown(SHUT_RDWR)` with unread data still reset there.
