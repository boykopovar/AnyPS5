# libkernel

## add Functional

- [Blocking sends](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) - on Windows a blocking send on a TCP socket waits for room with `WSAPoll` and then calls the host's blocking `send`, as `shutdown` does not end a Winsock send. Two threads that send on one socket can both see room; the second can then block in the host, where a `shutdown` of the send side does not wake it. A blocked send on a stream socket pair is not woken by `shutdown` either.
