# libc

## change [calloc]

- [calloc](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - the `libc.prx` a title ships is unmeasured for a count * size overflow, and so is a `count` or `size` of 0 beside a large other factor. On the default application heap an overflow returns null and leaves errno alone, as `libSceLibcInternal.sprx` does; `reallocarray`, `recallocarray` and the non-default path keep ENOMEM, following their sources.
