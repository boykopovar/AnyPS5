# libkernel

## remove [SO_BROADCAST on a stream socket]

## add Functional

- [SO_BROADCAST, SO_KEEPALIVE and SO_OOBINLINE on Windows](../../../core/libs/prx/libkernel/Socket/src/SocketOptions.cpp) (libkernel) - Winsock refuses `SO_BROADCAST` on a stream socket and `SO_KEEPALIVE` and `SO_OOBINLINE` on a datagram socket (error 10042, measured on Windows 11), so there they are kept as bits of the guest socket and never reach the host socket, where they would have no effect. They read back as set, as FreeBSD 11.4's [`sosetopt`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_socket.c#L2554-L2577) accepts them on any socket type, and an accepted socket inherits a kept `SO_BROADCAST` from its listener. Not measured on a console.

# libSceNet

## add Functional

- [sceNetSetsockopt and sceNetGetsockopt SO_BROADCAST on a stream socket](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - Winsock refuses `SO_BROADCAST` on a stream socket, and libSceNet sets and reads it on the host socket, so on Windows both fail on a TCP socket, where FreeBSD 11.4's [`sosetopt`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_socket.c#L2554-L2577) accepts it on any socket type. libkernel's `setsockopt` and `getsockopt` keep it as a bit for such a socket on Windows. libSceNet's results on a PS5 are not measured.
