# libc

## add Unknown function info

- [sl_add, sl_free, sl_find](../../../core/libs/prx/libc/src/StringList.cpp) (libc) - the header, the element array, the name and the stored strings are read and written through the checked helpers (`GuestCopyIn`, `GuestCopyOut`, `GuestWritable`, `CopyGuestString`), so an unreadable or unwritable one raises `GuestFault_nid_no_patch`. `sl_find` doubles the name copy from 4096 bytes until the name ends, so any name `sl_add` accepted is found, and a host allocation failure throws `std::bad_alloc` instead of reporting absence. `sl_free` still frees the pointers it reads from the array, so a pointer the guest did not allocate faults inside `free` as on the console. The console's behaviour on unmapped memory is unmeasured.
