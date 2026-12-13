# libc

## add Inventory exports declared elsewhere

- [bsearch](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) throws `std::invalid_argument` for a null comparator with a nonzero count, and `std::overflow_error` for a span past `SIZE_MAX`, where FreeBSD 11.4 [`bsearch.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/libc/stdlib/bsearch.c) calls the null comparator or wraps the address. Otherwise it probes as that file does: a zero element size probes only the base address, a null key goes to the comparator, and a null base is probed like any other address. The console's `bsearch` is unmeasured.
