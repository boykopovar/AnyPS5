# libSceNet

## add Functional

- [sceNetBind and sceNetConnect](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) on a stream socket fail with `EAFNOSUPPORT` for an IPv4 (`224.0.0.0/4`) or IPv6 (`ff00::/8`) multicast address, as libkernel's `bind` and `connect` do after FreeBSD 11.4's `tcp_usr_bind` and `tcp_usr_connect`; a connected socket's `sceNetConnect` keeps the host's `EISCONN`. Datagram sockets and IPv4-mapped multicast addresses still go to the host. A bound socket's `sceNetBind` still fails with `EINVAL` before the address is looked at, where `tcp_usr_bind` checks the address first. Not measured on a console.
