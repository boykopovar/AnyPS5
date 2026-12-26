# libSceIcu

## add Functional

- [Normalizer objects](../../../core/libs/prx/libSceIcu/NormalizerObject.cpp) build `icu::Normalizer` in the guest's ICU 68.2 layout (120 bytes) with its ICU 68.2 virtual table, which has no RTTI record. `fNorm2` and `fFilteredNorm2` point at host `Normalizer2` objects, and the `FilteredNormalizer2` for `UNORM_UNICODE_3_2` lives on the host heap instead of `uprv_malloc`. The `buffer` member keeps the 68.2 `UnicodeString` fields but no vtable pointer. The navigation members (`current`, `next`, `previous`, `first`, `last`, `reset`, `setIndexOnly`, `nextNormalize`, `previousNormalize`), `hashCode`, `getText`, the `setText` overloads and the `UnicodeString` constructors still throw; they call `UCharCharacterIterator` members or `UnicodeString` and `StringCharacterIterator` members that are still stubs. Unverified on a console. Closes when: compared with the console.
