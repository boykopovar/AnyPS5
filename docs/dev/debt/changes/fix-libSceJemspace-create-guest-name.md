# libSceJemspace

## add Unknown function info

- [sceJemspaceCreate and sceJemspaceGetStats](../../../core/libs/prx/libSceJemspace/Export.cpp) (libSceJemspace) - the guest `name` is read byte by byte with `GuestCopyIn_nid_no_patch` up to its terminator before the arena is allocated, so an unreadable byte raises `GuestFault_nid_no_patch` as the console's `strlen` would; the first 31 bytes are still stored in the arena name. The console's behaviour on unmapped memory is unmeasured. `sceJemspaceGetStats` copies its 32-byte and 8-byte snapshot through `GuestCopyOut_nid_no_patch` in the same order, so an unwritable statistics pointer raises `GuestFault_nid_no_patch` instead of crashing the host; an overlapping destination keeps the same snapshot ordering as the two sequential copies.
