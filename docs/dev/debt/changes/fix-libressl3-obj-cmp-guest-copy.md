# libSceLibreSsl3

## change [OBJ_cmp]

- [OBJ_cmp](../../../core/libs/prx/libSceLibreSsl3/src/ObjCmp.cpp) (libSceLibreSsl3) - both objects are read with `GuestCopyIn_nid_no_patch` and their encoded bytes are compared in 4096-byte checked chunks, so an unreadable object or encoded range throws the invalid-argument exception a null object throws, with `errno` preserved, instead of faulting the host; the console's behaviour on unmapped memory is unmeasured. The comparison rules are unchanged: an unequal length difference is returned first, equal negative lengths throw, and the first differing byte decides as an unsigned difference. Closes when: compared with the console.
