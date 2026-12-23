# libSceNet

## add Functional

- [sceNetBind, sceNetConnect, sceNetSendto and sceNetSendmsg](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - unmeasured on a console: they check an address as libkernel's `bind`, `connect` and `sendto` do after a payload process on a PS5 (firmware 13.60). A length above 255 fails with `ENAMETOOLONG` before the address is read, as FreeBSD 11.4's [`getsockaddr`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_syscalls.c#L1777-L1780) answers, and below 2 with `EINVAL`; then an `AF_INET` socket needs exactly 16 bytes and an `AF_INET6` one 28, or `EINVAL`, before the family is looked at, and another family fails with `EAFNOSUPPORT`. `sceNetBind` and `sceNetConnect` on an `AF_INET6` datagram socket with `IPV6_V6ONLY` cleared take a longer IPv4-mapped address and use its first 28 bytes, as libkernel does after FreeBSD 11.4's `udp6_bind` and `udp6_connect`; `sceNetSendto` refuses it with `EINVAL`.
