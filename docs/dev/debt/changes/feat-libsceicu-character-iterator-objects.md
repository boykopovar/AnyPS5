# libSceIcu

## add Functional

- [Character iterator objects](../../../core/libs/prx/libSceIcu/CharacterIteratorObject.cpp) remain unverified on a console. `UCharCharacterIterator::getText` and the `StringCharacterIterator` members other than `getStaticClassID` still throw. The abstract virtual slots call `__cxa_pure_virtual`. The vtables have no RTTI records. `UCharCharacterIterator::operator==` checks for a shared vtable or non-null `type_info` pointer in place of ICU 68.2's `typeid` comparison. Closes when: the remaining members work and the guest objects have been compared with the console.
