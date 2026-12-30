# libc

## add Functional

- [getcwd](../../../core/libs/prx/libc/src/General.cpp) (libc) - writing to a caller-provided `buffer` through `GuestCopyOut_nid_no_patch` returns null with `EFAULT` (`14`) on unwritable memory while preserving `errno` on success, matching FreeBSD 11.4's `kern___getcwd` `EFAULT` behaviour; console behaviour on unwritable buffers is unmeasured.
