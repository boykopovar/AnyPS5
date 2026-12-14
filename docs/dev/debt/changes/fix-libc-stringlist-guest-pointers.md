# libc

## add Unknown function info

- [sl_add, sl_free, sl_find](../../../core/libs/prx/libc/src/StringList.cpp) (libc) - the `StringList` is read with `GuestCopyIn_nid_no_patch` and written back with `GuestCopyOut_nid_no_patch`, so a list that cannot be read or written raises `GuestFault_nid_no_patch`; a null list still makes `sl_find` return null and `sl_free` return, while `sl_add` faults as the console's dereference would. `sl_find` copies the name with `CopyGuestString_nid_no_patch` in 4096-byte steps up to 64 KiB and faults on a name it cannot read; a name longer than that limit is treated as absent. The console's behaviour on unmapped memory is unmeasured.
