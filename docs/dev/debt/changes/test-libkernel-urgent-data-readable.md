# libkernel

## add Functional

- [Urgent data and readable streams on Linux](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel, libSceNet) - `select`, `pselect`, `poll` and `kevent` (`EVFILT_READ`, with `data` 0) pass on what the host says. While Linux reclaims memory in the control group of the process or one above it, and for a second after that, it calls a TCP stream readable although only an urgent byte waits ([`tcp_epollin_ready`](https://github.com/torvalds/linux/blob/v6.12/include/net/tcp.h#L1610-L1620)). `FIONREAD` is 0 then, and a blocking receive waits for the next normal byte. Without memory reclaim the stream is not readable. No title is known that uses urgent data. Closes when: a stream that holds only an urgent byte is never reported as readable, without a wait that spins while the host keeps saying so.
