# libSceIcu

## add Functional

- [UnicodeSet objects](../../../core/libs/prx/libSceIcu/UnicodeSetObject.cpp) build `icu::UnicodeSet` and `icu::UnicodeSetIterator` in the guest's ICU 68.2 objects (200 and 64 bytes) with ICU 68.2 virtual tables, which have no RTTI records. A set keeps its contents in a bundled ICU 78.1 `UnicodeSet`; the guest object holds its pointer in the `list` field and mirrors only `fFlags`, `bmpSet` and `stringSpan`, which the inline `isBogus` and `isFrozen` read. The empty string is never added, as in ICU 68.2. Pattern parsing, `toPattern`, `getString` and `UnicodeSetIterator::getString` still throw, and an iterator leaves `string` null for a string item. The private list operations throw for a list that is not an inversion list. `delete` releases a set from `uset_openEmpty` as `uset_close` does; the complete destructor on such a set, and deleting a property set, throw. Unverified on a console. Closes when: compared with the console.
