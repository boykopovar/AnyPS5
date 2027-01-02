# libkernel

## change [__inet_pton, inet_pton guest pointers]

- [__inet_pton, inet_pton guest pointers](../../../core/libs/prx/libkernel/Socket/src/AddressConversion.cpp) (libkernel) - a null or unreadable source, and a null or unwritable destination once the text is valid, call `GuestFault_nid_no_patch`, as a payload process on a PS5 (firmware 11.60) faulted for null and for `0x10`. Text that reaches unreadable memory before its terminator faults too, even where it is invalid before that point; the console's answer there is not measured. The source is copied through `CopyGuestString_nid_no_patch` with a 46-byte bound, enough for the longest valid IPv6 text and its terminator; text without a terminator in that bound is invalid syntax and leaves the destination untouched.

## change [__inet_ntop, inet_ntop source and destination]

- [__inet_ntop, inet_ntop source and destination](../../../core/libs/prx/libkernel/Socket/src/AddressConversion.cpp) (libkernel) call `GuestFault_nid_no_patch` for a null or unreadable source, even at a size of 0, and for a null or unwritable destination that is large enough, in the order of the other checks (family, source, `ENOSPC`, destination), as a payload process on a PS5 (firmware 11.60) faulted for null and for `0x10`. The text and the `AF_INET6` zero padding are written through `GuestCopyOut_nid_no_patch`; a destination that becomes unwritable inside the padding faults after the text is written, which is not measured.
