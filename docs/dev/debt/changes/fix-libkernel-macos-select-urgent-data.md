# libkernel

## change [poll on macOS and urgent data]

- [Urgent data on macOS](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) - a wait for urgent data in guest `poll`, `select`, `pselect` or libSceNet's socket poller wakes on the next 1 ms slice, and the console's stop once the normal stream passes the mark was not reproduced. XNU's `poll` never reports `POLLPRI`, so it is taken from a zero-timeout host `select` on the exceptional set, which tests `so_oobmark` or the mark as FreeBSD 11.4's [`sopoll_generic`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c#L3076-L3078) does; `poll` sets `POLLRDBAND` with it. `SIOCATMARK` misses urgent data behind normal data (macOS 26.7.3) and `recv(MSG_OOB | MSG_PEEK)` consumes the byte (26.7.3 and 27.0.1). Every other host is unchanged. Guest `send` and `recv` refuse `MSG_OOB`, so urgent data only comes from an outside peer
