# libSceIcu

## add Functional

- [UnicodeString::lastIndexOf](../../../core/libs/prx/libSceIcu/UnicodeStringSearch.cpp) has no console verification. The six overloads follow ICU 68.2 [unistr.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr.cpp#L1089-L1154) and [unistr.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/unistr.h#L4243-L4325). They assume a 64-byte guest UnicodeString and copy its full text before searching, so unreadable text throws even where ICU returns before reaching it. The overload with a source start and a target start is not implemented. Closes when: compared with the console.
