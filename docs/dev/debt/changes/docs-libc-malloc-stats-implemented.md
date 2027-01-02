# libc

## change [malloc_initialize, malloc_finalize, _malloc_fini]

- [malloc_initialize, malloc_finalize, _malloc_fini](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - read from PPSA01341's `libc.prx`, not measured on a console. The first two make one indirect call each through the allocator slots at `0x1a0ee0` (`0x60d0`) and `0x1a0ee8` (`0x60e0`) with no argument register written. `_malloc_fini` (`0x66f0`) calls that same `0x1a0ee8` slot, returns a non-zero result unchanged, and otherwise calls `[[0x1a43d0]+0x18]`, which is the same table, so its callback runs once here rather than twice. Both slots map onto the application heap, which reads the process parameters only while uninitialized and records the table's finalize callback at `0x18`. The hook is `void` here where the console tests its result, so `_malloc_fini` returns 0; a finalized heap throws `std::runtime_error` for a later allocation, and the console's answer for either is unknown.
