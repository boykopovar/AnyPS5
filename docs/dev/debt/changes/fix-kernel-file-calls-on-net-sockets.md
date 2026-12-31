# libkernel

## add Functional

- [read, write and message calls on libSceNet sockets](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) - `read`, `write`, `readv`, `writev`, their `sceKernel` forms, `sendmsg` and `recvmsg` on a `sceNetSocket` socket go through libSceNet's transfer code, as `send` and `recv` do. A receive returns no control data, and a send with control data throws. A write to a closed peer fails with `EPIPE` without raising `SIGPIPE`. Not measured on a console.
