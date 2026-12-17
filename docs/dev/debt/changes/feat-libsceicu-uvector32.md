# libSceIcu

## add Functional

- [32-bit vectors](../../../core/libs/prx/libSceIcu/Vector32Object.cpp) implement ICU 68.2's internal `icu::UVector32` (32 bytes) in the guest's layout, with an ICU 68.2 virtual table, which has no RTTI record. ICU 68.2's behaviour is kept where it looks wrong: `removeElementAt` past the end still lowers the count, `indexOf` with a negative start reads before the block, and `_init` ignores the status. A null or unreadable object, status or element block reports a guest fault where ICU dereferences it. Unverified on a console. Closes when: compared with the console.
