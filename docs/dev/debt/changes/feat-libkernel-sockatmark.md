# libkernel

## add Functional

- [sockatmark](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) returns the host TCP socket's out-of-band mark through `SIOCATMARK`, including libSceNet sockets borrowed through the existing native-socket lookup. Datagram sockets return zero as FreeBSD 11.4's `sockatmark` does. Its errors follow FreeBSD 11.4's `ioctl`: `EBADF` for a closed descriptor, `ENOTTY` for an open one that is not a socket. A payload process on firmware 12.40 found no `sockatmark` through `dlsym` in libkernel, libkernel_sys, libkernel_web or libSceLibcInternal, so the provider of Azahar's unqualified import remains unknown; `ioctl` with `SIOCATMARK` gave those errors, 0 for datagram, new and connected stream sockets, and 1 once the bytes ahead of an urgent byte were read. Windows inverts Winsock's flag; in a reported inline loopback test it read 0 at the urgent byte, where the console reads 1.
