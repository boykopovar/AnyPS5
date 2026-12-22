# libSceIcu

## add Functional

- [BytesTrie inline members](../../../core/libs/prx/libSceIcu/BytesTrieObject.cpp) - the constructors, `getState64`, `resetToState64`, `stop`, `skipValue` and `skipDelta` follow ICU 68.2 on its 32-byte object layout. Unreadable or unwritable guest memory throws, where ICU faults. `first` still throws: it needs `nextImpl`, which is not implemented.
