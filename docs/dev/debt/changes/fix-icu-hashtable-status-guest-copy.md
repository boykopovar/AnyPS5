# libSceIcu

## add Functional

- [Hashtable constructors, init, and initSize](../../../core/libs/prx/libSceIcu/HashtableObject.cpp) read and write guest `UErrorCode* status` values via `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch` while preserving `errno`, rejecting unreadable or unwritable status pointers with `std::invalid_argument` like the file's other parameter checks.
