# libSceNet

## add Functional

- [sceNetAccept](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - unmeasured on a console: with an address, the length is read first, so a null or unreadable length fails with `EFAULT` before the descriptor and the listening state are checked, as FreeBSD 11.4's [`accept1`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_syscalls.c#L310-L317) copies it in before `kern_accept4` and as libkernel's `accept` does.
