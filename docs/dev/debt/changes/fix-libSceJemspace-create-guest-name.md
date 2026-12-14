# libSceJemspace

## add Unknown function info

- [sceJemspaceCreate](../../../core/libs/prx/libSceJemspace/Export.cpp) (libSceJemspace) - the guest `name` is read byte by byte with `GuestCopyIn_nid_no_patch` up to its terminator before the arena is allocated, so an unreadable byte raises `GuestFault_nid_no_patch` as the console's `strlen` would; the first 31 bytes are still stored in the arena name. The console's behaviour on unmapped memory is unmeasured.
