# libScePosixForWebKit

## add Functional

- [getnameinfo](../../../core/libs/prx/libScePosixForWebKit/Resolver.cpp) - PS5 execution is unverified. It follows FreeBSD 11.4 [getnameinfo.c](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/net/getnameinfo.c), whose `hexname`, `getnameinfo_link` and `getnameinfo_un` are adapted as `HexName`, `LinkName` and `LocalName` with its copyright notice and BSD licence above them. Host, service and IPv6 zone names come from the host resolver. A null host for an AF_LINK address, which FreeBSD's [getnameinfo_link](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/net/getnameinfo.c#L412-L505) writes through, throws, except for an IEEE 1394 address shorter than 8 bytes.
