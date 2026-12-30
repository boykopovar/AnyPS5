# libSceNet

## add Functional

- [sceNetRecv, sceNetRecvfrom and sceNetRecvmsg](../../../core/libs/prx/libSceNet/Export.cpp) - a stream `MSG_WAITALL` call with a nonblocking socket or `MSG_DONTWAIT` keeps waiting after it has consumed some data, returning a short count on receive timeout or closure. The initial empty read still returns `EAGAIN`. This follows [FreeBSD 11.4 soreceive_generic](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_socket.c#L1829-L1885) and the libkernel measurement on PS5 firmware 12.40 recorded in the socket debt. Direct libSceNet behavior and `MSG_PEEK` combinations are unmeasured; P2P send, `sceNetRecv` peer receive without `MSG_WAITALL` and `sceNetRecvmsg` peer receive remain unsupported, while `sceNetRecvfrom` reads the host peer socket. PPSA38500 imports sceNetRecv ([audit](https://github.com/boykopovar/AnyPS5/discussions/27523)).
