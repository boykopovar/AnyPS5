# libkernel

## change [Socket error numbers]

- [Socket error numbers](../../../core/libs/prx/libkernel/Socket/include/SocketError.hpp) (libkernel) - a host socket error becomes the FreeBSD 11 `errno.h` number of the same name; the numbers are not checked on the console. Winsock `WSAESHUTDOWN` becomes `EPIPE`, as a send after `shutdown` does on FreeBSD, and a host error with no FreeBSD socket counterpart becomes `EIO`. Once a stream `connect` has failed, every later `connect` on that socket returns `ECONNREFUSED` instead of letting the host start another attempt, as FreeBSD 11.4's `tcp_usr_connect` answers any dropped connection, a timed-out one included. Windows reads the failure of a nonblocking attempt from the host `SO_ERROR`; Linux takes it from the refusal, abort, reset or timeout a retried `connect` reports. Not measured on a console.
