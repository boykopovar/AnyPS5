# libSceIcu

## add Functional

- [UVector32 push and queries](../../../core/libs/prx/libSceIcu/UVector32Object.cpp) - `size`, `lastElementi`, `operator!=`, `ensureCapacity` and `push` follow ICU 68.2 on its object layout, with its growth steps, capacity limit and error codes. Storage comes from `uprv_realloc`. Unreadable or unwritable guest memory throws, where ICU faults. The constructors and the remaining members still throw.
