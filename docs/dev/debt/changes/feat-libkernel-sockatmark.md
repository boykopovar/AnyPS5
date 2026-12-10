# libkernel

## add Functional

- [sockatmark](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) returns the host TCP socket's out-of-band mark through `SIOCATMARK`, including libSceNet sockets borrowed through the existing native-socket lookup. Datagram sockets return zero as FreeBSD 11.4's `sockatmark` does. Its errors follow FreeBSD 11.4's `ioctl` and are not measured on a console: `EBADF` for a closed descriptor, `ENOTTY` for an open one that is not a socket. Console behavior, the provider of Azahar's unqualified import, and differences between host TCP urgent-data handling remain unverified.
