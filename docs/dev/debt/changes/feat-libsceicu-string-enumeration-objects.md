# libSceIcu

## add Functional

- [StringEnumeration objects](../../../core/libs/prx/libSceIcu/StringEnumerationObject.cpp) build `icu::StringEnumeration` and `icu::UStringEnumeration` in the guest's ICU 68.2 layout with ICU 68.2 virtual tables, which have no RTTI records; `operator==` takes two objects for the same class when they share a vtable or a non-null `type_info` pointer in it. The `unistr` member gets a `UnicodeString` vtable made of this library's `UnicodeString` exports, several of which are still stubs. The `UnicodeString` steps that `unistr` needs are ported from 68.2, and a source string is read before it replaces `unistr`, so no temporary copy is made. A short source string longer than 27 units faults, where 68.2 copies past its buffer, and so does a reference count that is not 4-byte aligned. Unverified on a console. Closes when: compared with the console.
