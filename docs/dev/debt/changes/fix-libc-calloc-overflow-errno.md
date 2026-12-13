# libc

## change [calloc]

- [calloc](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - a count * size overflow on the default application heap returns null and leaves errno alone. A payload process on firmware 11.60 returned null with errno unchanged in six overflow cases (products 0 and 16 included), twice, from `libSceLibcInternal.sprx`; the console's log carries a heap message for them. A request of 2^60 bytes without overflow gives errno 22, as `defaultHeapAllocation` does. Not measured: the `libc.prx` a title ships, and `count` or `size` of 0 beside a large other factor. `reallocarray`, `recallocarray` and the non-default path keep ENOMEM, following their sources.
