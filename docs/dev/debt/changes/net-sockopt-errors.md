# libSceNet

## change `SO_PROTOCOL` on raw sockets throws

- [sceNetGetsockopt](../../../core/libs/prx/libSceNet/Export.cpp) - `SO_PROTOCOL` on a raw socket returns the protocol of the entry FreeBSD 11.4's `pffindproto` selects: the requested number for the exact raw entries in [in_proto.c](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/netinet/in_proto.c) and [in6_proto.c](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/netinet6/in6_proto.c), or the wildcard's `pr_protocol` 0 for any other nonzero protocol, which [sogetopt](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c) returns. The host mirrors both families. A raw socket created with protocol 0 throws because its selection is not mapped: FreeBSD's `socreate` uses `pffindtype` for zero and `rip_attach` accepts it. Stream and datagram sockets follow the same tables and `sogetopt`. The protocol values `0x1016` returns are not measured on PS5.

## change [IPV6_V6ONLY in sceNetSetsockopt and sceNetGetsockopt]

- [IPV6_V6ONLY in sceNetSetsockopt and sceNetGetsockopt](../../../core/libs/prx/libSceNet/Export.cpp) is unverified on PS5. The IPv6 level (41), option (27), exact integer input size, nonzero enable behavior, boolean readback and rejection after binding follow FreeBSD 11.4's [`ip6_ctloutput`](https://github.com/freebsd/freebsd-src/blob/releng/11.4/sys/netinet6/ip6_output.c). The shared libkernel option implementation applies the host's IPv6-only mode; disabling it permits IPv4-mapped traffic on a socket bound to the IPv6 wildcard address. Host network configuration controls IPv6 availability. Crimson Desert (PPSA25286) disables it, passing a 4-byte 0 at both of its two calls; of the other nine titles checked, only Borderlands 4 (PPSA01494) passes an IPv6-level option as a constant, one `IPV6_JOIN_GROUP` (12).

## change [SO_OOBINLINE]

- [SO_OOBINLINE](../../../core/libs/prx/libSceNet/Export.cpp) uses native TCP urgent-data handling; its urgent-pointer and signalling behavior has not been compared with PS5. The flag bit (0x100), non-stream flag storage and truncated readback follow FreeBSD 11.4 [sosetopt/sogetopt](https://github.com/freebsd/freebsd-src/blob/releng/11.4/sys/kern/uipc_socket.c).

## change [sceNetSetsockopt socket-level options]

- [sceNetSetsockopt and sceNetGetsockopt options the console has](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - a PS5 (firmware 13.59, payload process) accepts socket-level options this library does not model, and they still fail with `EOPNOTSUPP` here: `0x1`, `0x40`, `0x400`, `0x800`, `0x2000`, `0x20000` (`SO_USECRYPTO`, set in PPSA02225, on sockets other than P2P), `0x1003`, `0x1004`, `0x1017`, `0x1108`, `0x1201` (`SO_POLICY`, set in PPSA01494, PPSA21564, PPSA30839, PPSA31162) and `0x1203` both ways, `0x1011` to `0x1013` and `0x1107` on get, `0x4000`, `0x8000` and `0x1202` on set. `SO_NBIO` reads back `1` and `0x10000` the stored value, not the console's flag bits `0x100` and `0x10000`. Unmeasured: `0x40000` (`SO_USESIGNATURE`), let through so peer sockets reach it, levels on raw sockets, `IPPROTO_UDP` on IPv6 datagram sockets, and option numbers outside the scanned ranges, which get `ENOPROTOOPT`.

## change [SO_REUSEADDR, SO_REUSEPORT and SO_BROADCAST readback]

- [SO_REUSEADDR, SO_REUSEPORT and SO_BROADCAST readback](../../../core/libs/prx/libSceNet/Export.cpp) follows FreeBSD 11.4 flag-bit and truncated-output conventions; direct libSceNet results on PS5 remain unmeasured. Reuse flags and accepted-socket inheritance share the kernel model verified through libkernel_sys on firmware 13.60 in [#10330](https://github.com/boykopovar/AnyPS5/pull/10330). Host reuse behavior uses the existing kernel mapping: separate native options on Unix, combined SO_REUSEADDR on Windows with independent guest flag state. Windows still allows duplicate unicast binds with SO_REUSEADDR alone, unlike FreeBSD's separate SO_REUSEPORT requirement.

## change [SO_KEEPALIVE]

- [SO_KEEPALIVE](../../../core/libs/prx/libSceNet/Export.cpp) uses the host TCP keepalive timers and probe count, which can differ from the console. The boolean flag, bit-valued readback and truncated output follow FreeBSD 11.4's [sosetopt and sogetopt](https://github.com/freebsd/freebsd-src/blob/releng/11.4/sys/kern/uipc_socket.c), without PS5 hardware verification. Non-stream sockets retain the flag without sending probes, as FreeBSD does.

## change `TCP_NOPUSH`, `TCP_NOOPT`, `0x80` and other TCP options

- [sceNetSetsockopt, sceNetGetsockopt](../../../core/libs/prx/libSceNet/Export.cpp) - `TCP_NOPUSH`, `TCP_NOOPT`, `0x80` and other TCP options remain unsupported (`ENOPROTOOPT`). `TCP_NODELAY` sets on refused, reset or `TIME_WAIT` sockets can succeed through the host where FreeBSD 11.4's [tcp_ctloutput](https://github.com/freebsd/freebsd-src/blob/releng/11.4/sys/netinet/tcp_usrreq.c#L1498-L1502) returns `ECONNRESET`. Non-null unreadable kernel-timeout setter structures still lack a checked copy. The non-stream `IPPROTO_TCP` error (`EINVAL`) and `TF_NODELAY` flag readback follow FreeBSD, not PS5 measurements.

## change [SO_TYPE and SO_ACCEPTCONN]

- [SO_TYPE and SO_ACCEPTCONN](../../../core/libs/prx/libSceNet/Export.cpp) read the guest socket type and listening flag, with bit-valued listening results and truncated output following FreeBSD 11.4's [sogetopt](https://github.com/freebsd/freebsd-src/blob/releng/11.4/sys/kern/uipc_socket.c#L2667-L2693), without PS5 verification.
