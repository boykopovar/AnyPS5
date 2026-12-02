# libkernel

## remove [SO_BROADCAST on a stream socket]

# libSceNet

## add Functional

- [sceNetSetsockopt and sceNetGetsockopt SO_BROADCAST on a stream socket](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - Winsock refuses `SO_BROADCAST` on a stream socket, and libSceNet sets and reads it on the host socket, so on Windows both fail on a TCP socket, where FreeBSD 11.4's [`sosetopt`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_socket.c#L2554-L2577) accepts it on any socket type. libkernel's `setsockopt` and `getsockopt` keep it as a bit for such a socket on Windows. libSceNet's results on a PS5 are not measured.
