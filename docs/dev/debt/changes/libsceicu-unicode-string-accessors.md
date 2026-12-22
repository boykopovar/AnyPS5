# libSceIcu

## add Functional

- [UnicodeString storage accessors](../../../core/libs/prx/libSceIcu/UnicodeStringAccessors.cpp) - `length`, `hasShortLength`, `isWritable`, `isBufferWritable`, `doCharAt`, `getArrayStart` and `setArray` follow ICU 68.2 on its 64-byte object layout. Unreadable or unwritable guest memory throws, where ICU faults.
