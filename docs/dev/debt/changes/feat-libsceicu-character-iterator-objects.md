# libSceIcu

## add Functional

- [Character iterator objects](../../../core/libs/prx/libSceIcu/CharacterIteratorObject.cpp) build `icu::ForwardCharacterIterator`, `icu::CharacterIterator` and `icu::UCharCharacterIterator` in the guest's ICU 68.2 layout (8, 24 and 32 bytes) with ICU 68.2 virtual tables, which have no RTTI records; the abstract members are `__cxa_pure_virtual`. `UCharCharacterIterator::operator==` takes two objects for the same class when they share a vtable or a non-null `type_info` pointer in it, where 68.2 compares `typeid`. The `UCharCharacterIterator` navigation members, `hashCode`, `getDynamicClassID`, `setText` and `getText`, `CharacterIterator::firstPostInc` and `first32PostInc`, and every `StringCharacterIterator` member except `getStaticClassID` still throw; the `StringCharacterIterator` members copy, assign or compare a `UnicodeString`, whose members are still stubs. Unverified on a console. Closes when: compared with the console.
