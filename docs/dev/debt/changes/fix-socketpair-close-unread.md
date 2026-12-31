# libkernel

## add Functional

- [socketpair end closed with unread data](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) - on a Linux host the other end's receive after its queued data fails with `ECONNRESET` instead of returning 0, and a `SOCK_SEQPACKET` end fails with `ECONNRESET` before it returns that data. On Windows a `send` of the other end that is blocked during the close completes and its data is discarded instead of failing with `EPIPE`, and a `sendmsg` that passes descriptors and is blocked during the close never returns. FreeBSD 11.4 `unp_disconnect` leaves the queued data and then ends the stream
