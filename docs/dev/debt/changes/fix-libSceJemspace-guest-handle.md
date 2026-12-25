# libSceJemspace

## add Functional

- [sceJemspaceDestroy, sceJemspaceMalloc, sceJemspaceCalloc, sceJemspaceMemalign, sceJemspaceRealloc, sceJemspaceReallocalign, sceJemspacePosixMemalign, sceJemspacePurge and sceJemspaceGetStats](../../../core/libs/prx/libSceJemspace/Export.cpp) (libSceJemspace) - a non-null arena handle is read with `GuestCopyIn_nid_no_patch`; an unreadable handle raises `GuestFault_nid_no_patch` instead of crashing the host. The console's behaviour on unmapped arena handles is unmeasured.
