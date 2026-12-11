# libSceNet

## add Functional

- [sceNetRecv and sceNetRecvfrom](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) with `MSG_WAITALL` (0x40) on a stream socket - unmeasured on a console: they repeat the receive until the buffer is full, the peer shuts its side or a receive fails, and return what arrived if a later receive fails, as libSceNet's forward for libkernel's `recv` does. Each receive waits for its own `SO_RCVTIMEO`, so the call can wait longer than one timeout, and with `MSG_DONTWAIT` it returns what is queued, where FreeBSD 11.4's [`soreceive_generic`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c#L1849-L1885) keeps waiting after the first data and returns a short count only on a signal or the timeout. With `MSG_PEEK`, and on a datagram socket, one receive runs without the flag. `sceNetRecvmsg` still fails `MSG_WAITALL` with `EOPNOTSUPP`.
