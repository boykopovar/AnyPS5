# libkernel

## add Functional

- [recv and recvfrom on macOS](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) - when the host receive into guest memory fails with `EFAULT` on a datagram socket without `MSG_PEEK`, a second, non-blocking host receive discards the datagram. The two receives are separate operations, so another reader of the socket can take that datagram between them, and the discard then drops the next datagram instead.
