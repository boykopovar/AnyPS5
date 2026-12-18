# libSceIcu

## add Functional

- [uplrules_openForType](../../../core/libs/prx/libSceIcu/PluralRules.cpp) reads and updates guest `UErrorCode* status` pointers via `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch` while preserving `errno`; an unreadable or unwritable status pointer faults through `GuestFault_nid_no_patch(__func__)`.
