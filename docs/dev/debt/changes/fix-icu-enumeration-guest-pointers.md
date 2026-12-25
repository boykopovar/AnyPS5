# libSceIcu

## add Functional

- [UEnumeration guest pointer checks](../../../core/libs/prx/libSceIcu/Enumeration.cpp) (libSceIcu) - `uenum_close`, `uenum_count`, `uenum_unext`, and `uenum_next` copy guest `UEnumeration` and `UErrorCode` inputs/outputs via `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch` while preserving `errno`, rejecting faulted pointers without dereferencing them; console behavior on faulted pointers is unverified.
