# libSceIcu

## add Functional

- [CanonicalIterator](../../../core/libs/prx/libSceIcu/CanonicalIteratorObject.cpp) (libSceIcu) - the 15 `icu_68::CanonicalIterator` exports are unverified on a console and follow ICU 78.1 [caniter.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/caniter.cpp) over bundled Unicode 17 NFD/NFC data instead of the console's ICU 68 Unicode 13 tables. `permute` keeps ICU 68.2's four-parameter symbol while enforcing `PermuteDepthLimit` (8) and `getEquivalents2` enforces `ResultLimit` (4096). Returned and `Hashtable`-inserted strings carry an internal `UnicodeString` vtable and guest heap allocation while `icu_68::UnicodeString` destructors stay stubbed. Null or inaccessible guest pointers throw `std::invalid_argument` preserving `errno`. Closes when: compared with the console.
