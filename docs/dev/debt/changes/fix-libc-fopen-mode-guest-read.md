# libc

## add Unknown function info

- [fopen, freopen and fdopen mode string](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - the console's limit on the mode string and its result for one it cannot read are not measured. The three exports copy the mode with `CopyGuestString_nid_no_patch`, capped at 64 bytes, before parsing it; a mode without a terminator in its first 64 bytes gives `ENAMETOOLONG` (63), and an unreadable mode gives null with `errno` 14 when the call reaches the copy (a null `filename` in `freopen` answers 45 or 9 first).
