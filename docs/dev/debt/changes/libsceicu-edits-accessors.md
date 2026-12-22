# libSceIcu

## add Functional

- [Edits accessors](../../../core/libs/prx/libSceIcu/EditsObject.cpp) - `hasChanges`, `lastUnit`, the default `Edits::Iterator` constructor and the iterator's `hasChange`, `oldLength`, `newLength`, `sourceIndex` and `replacementIndex` follow ICU 68.2 on its object layouts. Unreadable or unwritable guest memory throws, where ICU faults. Recording edits and moving an iterator still throw.
