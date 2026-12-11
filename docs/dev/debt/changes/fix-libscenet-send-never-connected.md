# libSceNet

## add Functional

- [sceNetSend, sceNetSendto and sceNetSendmsg](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - unmeasured on a console: without an address on a stream socket on which `sceNetConnect` was never called and that was not accepted, such as a new or a listening one, they fail with `ENOTCONN` without asking the host, also when the socket is shut for sending, where FreeBSD 11.4's [`sosend_generic`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_socket.c#L1260-L1292) reports `EPIPE` first. Otherwise this follows `sosend_generic`, as libkernel's `send` does; Linux would answer `EPIPE`.
