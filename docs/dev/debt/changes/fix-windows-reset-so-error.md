# libkernel

## add Functional

- [SO_ERROR after a connection reset](../../../core/libs/prx/libkernel/Socket/include/SocketReset.hpp) (libkernel) - on Windows, for libSceNet sockets too, the reset stays readable: `SO_ERROR` reports it once, also when a receive has already returned it, and a receive keeps returning `ECONNRESET`. FreeBSD 11.4 keeps one `so_error` that the first of them takes; a later receive returns 0. Not measured on a console.
