# libSceNet

## change `TCP_NOPUSH`, `TCP_NOOPT`, `0x80` and other TCP options remain unsupported

- [sceNetSetsockopt, sceNetGetsockopt](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) at level `IPPROTO_TCP` - `TCP_NOPUSH`, `TCP_NOOPT` and `0x80` are only stored and do not change what the socket does; they run libkernel's option code, which follows a payload process on a PS5 (firmware 13.60), including `TCP_NOPUSH` on an accepted socket, and are unmeasured through libSceNet. Unrecognized TCP options fail with `ENOPROTOOPT`. `TCP_NODELAY` sets on refused, reset or `TIME_WAIT` sockets can succeed through the host where FreeBSD 11.4's [tcp_ctloutput](https://github.com/freebsd/freebsd-src/blob/releng/11.4/sys/netinet/tcp_usrreq.c#L1498-L1502) returns `ECONNRESET`. Non-null unreadable kernel-timeout setter structures still lack a checked copy. The non-stream `IPPROTO_TCP` error (`EINVAL`) and `TF_NODELAY` flag readback follow FreeBSD, not PS5 measurements.
