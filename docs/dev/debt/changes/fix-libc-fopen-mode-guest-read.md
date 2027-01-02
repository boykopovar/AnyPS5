# libc

## add Unknown function info

- [fopen, freopen and fdopen mode string](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - the console's limit on the mode string is not measured. When a call reaches the copy, the three exports copy the mode with `CopyGuestString_nid_no_patch`, capped at 64 bytes, before parsing it; 64 readable bytes without a terminator give `ENAMETOOLONG` (63), and an unreadable mode gives null with `errno` 14. `fopen` calls `GuestFault_nid_no_patch` for a null mode and for one whose first byte cannot be read, as a payload process on a PS5 (firmware 11.60) faulted for null and for `0x10`; a mode that becomes unreadable after its first byte, and `freopen` and `fdopen`, were not measured and keep `errno` 14. `freopen` answers 22 for a null stream or mode and 45 or 9 for a null filename before the copy.
