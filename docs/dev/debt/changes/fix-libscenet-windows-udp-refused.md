# libSceNet

## add [sceNetConnect, sceNetRecv, sceNetRecvfrom and sceNetRecvmsg]

- [sceNetConnect, sceNetRecv, sceNetRecvfrom and sceNetRecvmsg](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) on Windows turn Winsock's ICMP port-unreachable report (`SIO_UDP_CONNRESET`) off at socket creation and on after a UDP `sceNetConnect`, as libkernel does. A connected UDP socket's receive fails with `ECONNREFUSED` (61) instead of `ECONNRESET` (54) after a port-unreachable reply. `sceNetConnect` to port 0 or `AF_UNSPEC` turns the report off again, so an unconnected socket ignores the reply. On Linux and macOS the host already maps it. `sceNetSend` and `SO_ERROR` do not take the pending error, where FreeBSD 11.4's `soreceive_dgram` does for a send and `sogetopt` does for `SO_ERROR`. Closes when: `sceNetSend` returns the error on a connected UDP socket after a port-unreachable reply, as FreeBSD does
