# libSceNet

## add Functional

- [sceNetShutdown](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - unmeasured on a console: an unknown descriptor fails with `EBADF` before an invalid `how` is refused with `EINVAL`, as FreeBSD 11.4's [`kern_shutdown`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_syscalls.c#L1354-L1370) looks the descriptor up before [`soshutdown`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_socket.c#L2343-L2349) checks `how`, and as libkernel's `shutdown` does.
