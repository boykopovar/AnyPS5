# libSceIcu

## add Functional

- [Constrained field position](../../../core/libs/prx/libSceIcu/ConstrainedFieldPosition.cpp) faults unreadable or unwritable guest handle, index, and error pointers via `GuestFault_nid_no_patch(__func__)` where ICU dereferences them, while preserving `errno`, keeping incoming error status short-circuiting and host-side position storage unchanged. `ucfpos_open` touches the error only when allocation fails, as ICU does.
