# libSceNet

## change [sceNetSendmsg and sceNetRecvmsg]

- [sceNetSendmsg and sceNetRecvmsg](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) copy iovecs through one host buffer and accept only `sceNetSend`/`sceNetRecv` flags; a receive returns no control data. `sceNetSendmsg` follows FreeBSD 11.4's [sendit](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_syscalls.c) for control bounds, `EFAULT`, TCP `EINVAL`/`EPIPE` and raw IPv4; datagram records follow `udp_output` and `ip6_setpktopts`: IPv4 `IP_TOS`/`IP_SENDSRCADDR`, IPv6 `IPV6_PKTINFO`/`IPV6_HOPLIMIT`/`IPV6_TCLASS`/`IPV6_DONTFRAG`; flow records are ignored. Valid `IPV6_NEXTHOP`, extension-header, `IPV6_USE_MIN_MTU` and `IPV6_PREFER_TEMPADDR` records and Windows effectful controls throw through `NotImplemented_nid_no_patch`. Interface mapping, non-local source errors and error order are unmeasured.
