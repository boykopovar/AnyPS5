# libSceIcu

## add Functional

- [icu::Edits objects](../../../core/libs/prx/libSceIcu/EditsObject.cpp) (libSceIcu) - `Edits::Iterator::toString` throws `NotImplemented_nid_no_patch`: it appends to a guest `UnicodeString`, whose `append` exports throw. The other exports follow the ICU 68.2 source and object layout and are not measured on a console. A null or unreadable object, status, or `array` the call reads, and an unwritable one it writes, call `GuestFault_nid_no_patch`; the object is written back once at the end of a call, so a call that faults can leave it with fewer changes than the console does.
