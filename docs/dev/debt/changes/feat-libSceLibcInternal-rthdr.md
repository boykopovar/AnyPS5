# libSceLibcInternal

## add Unknown function info

- [inet6_rthdr_* and inet6_rth_* routing-header functions](../../../core/libs/prx/libSceLibcInternal/Rthdr.cpp) (libSceLibcInternal) - follow FreeBSD 11.4's [`rthdr.c`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/net/rthdr.c) in its default build: type 0 only and the loose flag only. `inet6_rthdr_getaddr` differs from that build: it counts addresses from one, as RFC 2292 does, where FreeBSD returns slot `idx`. `inet6_rthdr_lasthop`, `inet6_rthdr_segments`, `inet6_rthdr_getaddr` and `inet6_rthdr_getflags` read the header with a checked copy and fault the guest on an unreadable or null pointer; the other functions still access the caller's buffers directly. `inet6_rthdr_reverse` is not provided, as FreeBSD compiles it out. The console's layout and behavior are not measured.
