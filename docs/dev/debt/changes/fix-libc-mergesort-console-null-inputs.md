# libc

## change [mergesort]

- [mergesort](../../../core/libs/prx/libc/src/Mergesort.cpp) (libSceLibcInternal, implemented in libc) - the console's `libSceLibcInternal.sprx` (SDK 4.5x build of `J03950001`, 0x762D0) checks neither the base nor the comparator. As there, one element returns 0 after the scratch allocation without reading the base or calling the comparator, and from two elements a null comparator faults at the first comparison after the allocation. A null base from two elements and a size product that overflows throw, where the console does not check them. The sort follows FreeBSD 11.4's [`merge.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/libc/stdlib/merge.c), whose argument checks that library matches (an element size under 4 sets `errno` to `EINVAL` and returns -1, a failed `malloc` of the count times the size plus 8 bytes returns -1); its order of comparator calls is checked against libbsd's copy of `merge.c`, not on a console
