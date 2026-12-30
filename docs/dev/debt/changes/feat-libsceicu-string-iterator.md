# libSceIcu

## add Functional

- [icu::StringCharacterIterator and icu::UnicodeStringAppendable objects](../../../core/libs/prx/libSceIcu/StringIteratorObjects.cpp) (libSceIcu) follow the ICU 68.2 source and object layout and are not measured on a console. The virtual tables have no RTTI record, and two iterators count as the same class when they share a virtual table. An object, text or result that cannot be read or written calls `GuestFault_nid_no_patch`.
