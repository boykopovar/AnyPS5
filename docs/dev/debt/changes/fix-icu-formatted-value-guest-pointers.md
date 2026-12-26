# libSceIcu

## add Functional

- [ufmtval_getString and ufmtval_nextPosition](../../../core/libs/prx/libSceIcu/FormattedValue.cpp) read and update guest `UErrorCode* ec` pointers via `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch` while preserving `errno`; an unreadable or unwritable error pointer faults through `GuestFault_nid_no_patch(__func__)`.
