# libSceNet

## add Functional

- [sceNetSendto and sceNetSendmsg](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) to port 0 on a datagram socket follow libkernel's `sendto`: `EADDRNOTAVAIL` on an `AF_INET6` socket even when bound or connected, as FreeBSD 11.4's `udp6_output` checks the port first (`ENXIO` for a link-local scope that names no interface; a v4-mapped destination with `IPV6_V6ONLY` cleared still goes to the host), and on an `AF_INET` socket `EADDRNOTAVAIL` unless it is connected or bound to a specific address and port with a destination other than `INADDR_ANY` and `INADDR_BROADCAST`, where the length is returned without the host. An unreadable buffer fails with `EFAULT` first. Not measured through libSceNet on a console.
