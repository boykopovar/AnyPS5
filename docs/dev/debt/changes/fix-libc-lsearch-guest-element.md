# libc

## add Unknown function info

- [lsearch element copy](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - the appended element is read from the key with `CopyGuestRange` before `*nelp` is published, so an unreadable key throws the invalid-argument exception with `errno` preserved and leaves both the array and the count unchanged; the element is then staged in a host buffer of `size` bytes and written back with `GuestCopyOut_nid_no_patch` in 4096-byte steps, so an unwritable span throws the same exception after the count is published and may leave part of the element stored. A `size` the host cannot allocate fails with the allocation's own exception. The array is still scanned in place and the comparator still receives pointers into it, because that is the caller's contract. The console's behaviour on unmapped memory is unmeasured.
