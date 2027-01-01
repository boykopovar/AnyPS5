# libc

## add Functional

- [fputs](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - a null string faults, as the SDK 7.00 `libc.prx` does. The first byte is copied through guest memory; a nonempty write that the stream refuses returns -1 without scanning the rest. A permitted write copies the whole string through guest memory into one host buffer, then calls `std::fputs` once and returns that result. If that host copy cannot be allocated, `fputs` returns EOF with errno 12. An unreadable or unterminated pointer faults instead of reading host-side. The console's result for an inaccessible non-null `fputs` string is not measured. Closes when: measured on a PS5
