# libSceJemspace

## add Functional

- [sceJemspacePosixMemalign](../../../core/libs/prx/libSceJemspace/Export.cpp) copies the allocated pointer to the guest `allocation` result with `GuestCopyOut_nid_no_patch` and calls `GuestFault_nid_no_patch` when that result is not writable, including a null one; the allocation is released first. The console's answer for an unwritable result is not measured, so this is a host safety fallback. The invalid-alignment (22) and allocation-failure (12) returns are unchanged.
