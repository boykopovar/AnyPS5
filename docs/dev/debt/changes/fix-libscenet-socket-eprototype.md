# libSceNet

## add Functional

- [sceNetSocket](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) in `AF_INET` or `AF_INET6` fails a type other than `SOCK_STREAM`, `SOCK_DGRAM`, `SOCK_RAW` and the two P2P types with `EPROTOTYPE` when the protocol is 0 and the type is not 0, and with `EPROTONOSUPPORT` otherwise, as FreeBSD 11.4's [`socreate`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_socket.c#L482-L495) does and as libkernel's `socket` does, which matches what a payload process on a PS5 (firmware 13.60) got from `socket`. `sceNetSocket` itself was not measured on a console.
