# libSceIcu

## add Functional

- [UCharsTrie inline members](../../../core/libs/prx/libSceIcu/UCharsTrieObject.cpp) - the copy constructors, `resetToState64`, `stop`, `readValue`, `jumpByDelta`, `valueResult` and `Iterator::getString` follow ICU 68.2 on its object layouts. Unreadable or unwritable guest memory throws, where ICU faults. `first` still throws: it needs `nextImpl`, which is not implemented.
