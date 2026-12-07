# libc

## change [recallocarray]

- [recallocarray](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - adapted from OpenBSD `lib/libc/stdlib/recallocarray.c` at commit `2cb7cdfc21` (ISC licensed, Otto Moerbeek): console behavior is unmeasured. Delegates to `calloc` on null pointer, checks multiplication overflow on new and old counts setting `ENOMEM` (12) and `EINVAL` (22), zeroes small shrunken tails in place (under half the old size and modeled 16 KiB page size), taking old count on trust as in reference (a caller passing `oldnmemb` larger than the block reaches past it), and otherwise allocates new storage, copies elements, zeroes new memory or clears the old allocation, and frees old pointer. Reading the old block and clearing it go through `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch`; an unmapped or unwritable old block sets `EFAULT` (14), returns null and leaves it allocated, where the firmware faults.
