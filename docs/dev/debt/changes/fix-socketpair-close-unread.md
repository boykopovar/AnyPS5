# libkernel

## add Functional

- [socketpair end closed with unread data](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) - FreeBSD 11.4 `unp_disconnect` leaves the data the other end has queued and then ends its stream. On a Linux host the other end's receive after that data fails with `ECONNRESET` instead of returning 0, and a `SOCK_SEQPACKET` end fails with `ECONNRESET` before it returns the data. On Windows a `send` of the other end that is blocked during the close completes and its data is discarded, where FreeBSD fails it with `EPIPE`
