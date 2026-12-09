# libc

## add Functional

- [`_Vacopy` and `_new_setup` guest pointer checks](../../../core/libs/prx/libc/src/RuntimeSupport.cpp) (libc) - `_Vacopy_nid_postfix` reads the 24-byte `va_list` via `GuestCopyIn_nid_no_patch`, opens `GuestArena::HostWrite` before preflighting writability across all 24 destination bytes, and commits via `GuestCopyOut_nid_no_patch`, while `CrtNewSetup_nid_no_patch` / `_new_setup_nid_postfix` copies the size and only the slot groups bounded by `size` via `GuestCopyIn_nid_no_patch`; inaccessible or unwritable pointers throw `std::invalid_argument` while preserving `errno` instead of faulting, whereas PS5 firmware faults on inaccessible pointers and its behavior is not measured on a console.
