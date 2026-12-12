# libkernel

## add Functional

- [listen](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) - on macOS a stream listener gets a host backlog of `3 * backlog / 2 + 1`, with the backlog capped at 128, the queue FreeBSD 11.4 holds before `sonewconn` refuses ([uipc_socket.c:570](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_socket.c#L570)). macOS caps it at its own `somaxconn` of 128, so a backlog above 85 holds fewer connections than on the console, and on macOS 27.2 a TCP queue took up to two more than its backlog in some runs. A backlog of 0 or less is passed unchanged: macOS takes it as `somaxconn` and held every connection tried, where FreeBSD holds one for 0 and takes a negative backlog as `somaxconn`. Not measured on a console.
