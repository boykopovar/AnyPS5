# libSceIcu

## change Guest copy access

- [Guest copy access](../../../core/libs/prx/libSceIcu/Copy.cpp): the copies and concatenations read the source and any existing destination string through page-bounded `GuestCopyIn` windows and write with `GuestCopyOut`, stopping where [ICU 78.1 ustring.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ustring.cpp) stops. A null or unreadable unit that ICU dereferences raises a guest fault when the scan reaches it. String copies read and store runs that stay within one 4 KiB source page and one destination page, so they fault on the access ICU faults on (it stores each unit before reading the next), with the earlier units written. `u_memcpy` reads and writes up to 0x800 units at a time, so a destination fault can precede reading later source chunks. Nonpositive counts read nothing. Mapping writability and write-watch support follow the platform GuestArena backend.
