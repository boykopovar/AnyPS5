# libSceIcu

## add Functional

- [Hashtable constructors, init, and initSize](../../../core/libs/prx/libSceIcu/HashtableObject.cpp) read and write guest `UErrorCode* status` values via `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch` while preserving `errno`, rejecting unreadable or unwritable status pointers via `NotImplemented_nid_no_patch(__func__)`.
