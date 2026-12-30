# libSceIcu

## add Functional

- [CharsetDetection guest pointer checks](../../../core/libs/prx/libSceIcu/CharsetDetection.cpp) (libSceIcu) - `error` and `found` guest pointers are read and written with `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch` while preserving `errno`, only where ICU reads or writes them: the status when it changes, and `found` unless no text is set. A faulted pointer calls `GuestFault_nid_no_patch(__func__)`; console behavior on faulted pointers is unverified.
