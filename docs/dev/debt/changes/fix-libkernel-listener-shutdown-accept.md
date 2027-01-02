# libkernel

## add Functional

- [shutdown and accept on a listening socket](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) - unmeasured on a console. Shutting the read side, alone or with the write side, fails with `ENOTCONN`; a blocking `accept` then takes the queued connections and after that fails with `ECONNABORTED`, a non-blocking one with `EAGAIN`, as FreeBSD 11.4's [`soshutdown`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c#L2352-L2383) and [`kern_accept4`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_syscalls.c#L383-L392) do. On Linux the host also closes the listener, so queued connections are lost. A write-only shutdown does not close the listen state.
