# libkernel

## change [MSG_DONTWAIT]

- [MSG_DONTWAIT](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) on Windows can still block on a datagram receive or a stream peek if another reader takes the data after `WSAPoll` reports it ready. A large send can also block until all bytes are sent, where FreeBSD 11.4's `sosend_generic` returns a partial count. Winsock has no per-call nonblocking flag. For plain `recv(MSG_DONTWAIT)` on connected streams, readers recheck readiness under the receive lock. A reader that lost the byte returns `EAGAIN`, as measured on [PS5 firmware 9.20](https://github.com/boykopovar/AnyPS5/issues/10943#issuecomment-7074097760) for TCP and local stream pairs. Linux and macOS pass `MSG_DONTWAIT` to the host.
