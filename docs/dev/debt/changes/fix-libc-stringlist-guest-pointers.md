# libc

## add Unknown function info

- [sl_add, sl_free, sl_find](../../../core/libs/prx/libc/src/StringList.cpp) (libc) - the list header is read with `GuestCopyIn_nid_no_patch`; `sl_add` checks the header is writable with `GuestWritable_nid_no_patch` before `reallocf` releases the old array and writes the new count and array back with `GuestCopyOut_nid_no_patch`, so an unreadable or unwritable header raises `GuestFault_nid_no_patch`. `sl_find` copies the name with `CopyGuestString_nid_no_patch` in 4096-byte steps and doubles the capacity up to 65536 bytes; a name it cannot read raises `GuestFault_nid_no_patch`, a name longer than 65536 bytes is treated as absent, and a host allocation failure propagates as `std::bad_alloc` instead of reporting a matching entry as absent. A null list behaves as before: `sl_find` returns null, `sl_free` returns, and `sl_add` faults as the console's dereference would. The console's behaviour on unmapped memory is unmeasured.
