# libSceIcu

## change Guest copy access

- [Guest copy access](../../../core/libs/prx/libSceIcu/Copy.cpp): the copies and concatenations read the source, and the destination's existing string for a concatenation, through page-bounded `GuestCopyIn` windows and write with `GuestCopyOut`, stopping where [ICU 78.1 ustring.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ustring.cpp) stops. A null or unreadable unit that ICU dereferences raises a guest fault when the scan reaches it, so a concatenation that finds no destination terminator faults before reading the source. An unwritable destination faults after the source is read, where ICU may already have written a prefix. Nonpositive counts still read nothing. Mapping writability and write-watch support follow the platform GuestArena backend.
