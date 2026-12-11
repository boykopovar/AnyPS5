# libSceNet

## change [SO_SNDBUF and SO_RCVBUF validation]

- [SO_SNDBUF and SO_RCVBUF validation](../../../core/libs/prx/libSceNet/Export.cpp) follows the sizes libkernel keeps as measured on a PS5 (firmware 13.60): a new stream socket reports 32768 and 65536, any other type 9216 and 42080, an accepted socket takes its listener's sizes, a size above 5592405 fails with `ENOBUFS` and a larger accepted size reads back as at most 524288. The host socket still gets the requested size and its own limits. Nonpositive sizes fail with `EINVAL` before changing the native socket, following FreeBSD 11.4 [sosetopt](https://github.com/freebsd/freebsd-src/blob/releng/11.4/sys/kern/uipc_socket.c#L2494-L2509).
