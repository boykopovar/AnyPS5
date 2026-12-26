# libSceIcu

## add Functional

- [Character iterator navigation](../../../core/libs/prx/libSceIcu/CharacterIteratorObject.cpp) fills the navigation, assignment, text replacement, class ID and hashing gaps in the character iterator objects entry. The methods follow the [ICU 68.2 iterator](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uchriter.cpp). The class ID is stable within the process. The UTF-16 buffer stays caller owned. `UCharCharacterIterator::getText` and the string iterator members that need a guest `UnicodeString` still throw. Unverified on a console. Closes when: compared with the console.
