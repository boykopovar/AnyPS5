# libSceIcu

## add Functional

- [icu::BytesTrie and icu::UCharsTrie objects](../../../core/libs/prx/libSceIcu/StringTrieObject.cpp) (libSceIcu) - the copy constructor and assignment of `UCharsTrie::Iterator` throw `NotImplemented_nid_no_patch`: they copy a guest `UnicodeString`, whose copy exports throw. The other exports follow the ICU 68.2 source and object layout and are not measured on a console. An object, trie, text or result that is null or cannot be read or written calls `GuestFault_nid_no_patch`.
