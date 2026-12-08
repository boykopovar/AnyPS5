# libkernel

## change through hooks libSceNet registers

- [close](../../../core/libs/prx/libkernel/File/src/Stdio.cpp), [setsockopt, getsockopt, bind, getsockname, send, recv, sendto and recvfrom](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) reach a [libSceNet](../../../core/libs/prx/libSceNet/Export.cpp) socket through hooks libSceNet registers, as `select` and `poll` poll them and `fcntl` answers `F_GETFL` and `F_SETFL`, failing other commands with `EINVAL`; the other libkernel socket calls do not. The forwarded address and transfer calls validate arguments in libkernel, then run libSceNet's path: `sendto` to port 0 lacks libkernel's answer, an over-long IPv4-mapped `bind` is refused, and stream `MSG_WAITALL` is a loop of receives. libSceNet numbers its sockets from 32 in its own table, so a CRT file descriptor and a socket can share a number; `close` then closes the socket. On the console both are one kernel descriptor space

# libSceNet

## add Functional

- [sceNetSendto and sceNetSendmsg](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) with an address on a connected stream socket - unmeasured on a console: the address is not used once its length is from 2 to 255 bytes and it can be read, as FreeBSD 11.4's [`tcp_usr_send`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/netinet/tcp_usrreq.c#L955-L975) only connects to it on a socket that is not yet connected and as libkernel's `sendto` does, so another family or a wrong length for the socket's family is not refused there either.
