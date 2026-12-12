# libc

## add Unknown function info

- [fopen](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) returns null for a null file name and does not touch `errno`, and null with `errno` 14 for a name on an unreadable page or an unterminated name that runs into one, instead of throwing or crashing the host. A PS5 payload process (firmware 11.60, prototypes assumed, title use not established) returned null in one run, with `errno` 0 after the null name (it was 0 before the call, no other value was tried) and 14 after the other two; the null mode pointer and `freopen` were not changed. On the console `freopen` with a null name returned null and left a stream that aborted in `fclose`, which this code does not reproduce. A name of 1024 bytes or more now fails with `ENAMETOOLONG`, not measured.
