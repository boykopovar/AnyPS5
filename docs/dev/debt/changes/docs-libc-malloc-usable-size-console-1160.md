# libc

## change [malloc_usable_size]

- [malloc_usable_size](../../../core/libs/prx/libc/src/ApplicationHeap.cpp) (libc) - larger sizes and a title process are not measured on a console. With the default allocator it returns the size the block was requested with (the range registered for it). In a PS5 payload process (firmware 11.60, one run) the system `libSceLibcInternal` did the same: 1 for `malloc(1)`, 100 for `malloc(100)`, `memalign(64, 100)` and `posix_memalign(64, 100)`, and 0 for a null pointer. With an application allocator it calls entry 9 of the replacement table (`malloc_usable_size` in KytyPS5's `MallocReplace` order) and throws when the table leaves it null, like `malloc_stats_fast`
