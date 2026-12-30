# libSceIcu

## add Functional

- [icu::UnicodeString objects](../../../core/libs/prx/libSceIcu/UnicodeStringObject.cpp) (libSceIcu) - the constructors, `extract` and `doCodepageCreate` that take a converter or a codepage name, and `caseMap`, throw `NotImplemented_nid_no_patch`. The default codepage of the `const char*` constructors and of `extract` is assumed to be UTF-8, the ICU build option for it is not measured. The other exports follow the ICU 68.2 source and object layout and are not measured on a console; `foldCase` and `caseCompare` use the case data of the bundled ICU 78.1. The virtual table has no RTTI record. An object, text or result that cannot be read or written calls `GuestFault_nid_no_patch`; the object is written back once at the end of a call.
