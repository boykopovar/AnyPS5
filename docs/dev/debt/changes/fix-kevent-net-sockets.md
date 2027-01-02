# libkernel

## add Functional

- [kevent, sceKernelAddReadEvent and sceKernelAddWriteEvent on libSceNet sockets](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel, libSceNet) - a descriptor from `sceNetSocket` or `sceNetAccept` takes the same read and write filters as one from `socket`, through the host socket that libSceNet lends to libkernel, with the same host limits, and `sceNetSocketClose` removes its events, as FreeBSD 11.4's [`knote_fdclose`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/kern_event.c) does. `EV_CLEAR` on such a socket follows the kevent EV_CLEAR on a socket or a pipe entry: on Windows libSceNet counts its receives, accepted connections and refused sends next to the host socket, as libkernel does for its own. Not measured on a console
