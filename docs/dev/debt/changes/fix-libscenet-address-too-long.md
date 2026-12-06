# libSceNet

## add Functional

- [sceNetBind, sceNetConnect, sceNetSendto and sceNetSendmsg](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - an `AF_INET` address of 17 to 255 bytes, or an `AF_INET6` one of 29 to 255, is still taken, and a long enough address of the other family fails with `EAFNOSUPPORT`, where a payload process on a PS5 (firmware 13.60) got `EINVAL` from libkernel's `bind`, `connect` and `sendto` for any length but its socket family's; these calls themselves are not measured on a console. An address longer than 255 bytes fails with `ENAMETOOLONG` before it is read, as it did there and as FreeBSD 11.4's [`getsockaddr`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_syscalls.c#L1777-L1780) answers.
