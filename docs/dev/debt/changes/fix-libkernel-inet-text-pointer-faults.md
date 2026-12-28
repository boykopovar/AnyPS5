# libkernel

## change [__inet_pton, inet_pton guest pointers]

- [__inet_pton, inet_pton guest pointers](../../../core/libs/prx/libkernel/Socket/src/AddressConversion.cpp) (libkernel) - a non-null unreadable source or unwritable destination returns -1 with `EFAULT`, where a payload process on a PS5 (firmware 11.60) faulted at `0x10`. This is kept as a host-safety fallback: 26 of 53 titles checked import `inet_pton`, and no log records the pointers they pass. A null source, or a null destination once the text is valid, calls `GuestFault_nid_no_patch`, as measured there. The source is copied through `CopyGuestString_nid_no_patch` with a 46-byte bound, enough for the longest valid IPv6 text and its terminator; text without a terminator in that bound is invalid syntax and leaves the destination untouched.

## change [__inet_ntop, inet_ntop source and destination]

- [__inet_ntop, inet_ntop source and destination](../../../core/libs/prx/libkernel/Socket/src/AddressConversion.cpp) (libkernel) return null with `EFAULT` for a non-null source or destination that is not mapped, in the order of the other checks (family, source, `ENOSPC`, destination), where a payload process on a PS5 (firmware 11.60) faulted at `0x10`. This is kept as a host-safety fallback: 13 of 53 titles checked import `inet_ntop`, and no log records the pointers they pass. A null source, even at a size of 0, and a null destination that is large enough call `GuestFault_nid_no_patch`, as measured there. The text and the `AF_INET6` zero padding are written through `GuestCopyOut_nid_no_patch`.
