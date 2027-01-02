# libkernel

## add Functional

- [MSG_PEEK with MSG_WAITALL on Windows](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) - returns what is queued, as libSceNet does, also when that is less than the buffer: Winsock refuses the two flags together. On Linux and macOS the host's rules still apply. A payload process on a PS5 (firmware 12.40) got 100 bytes at once with 30 queued, the first send's bytes repeated.
