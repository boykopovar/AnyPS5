# libSceIcu

## add Functional

- [CanonicalIterator](../../../core/libs/prx/libSceIcu/CanonicalIteratorObject.cpp) (libSceIcu) - the 15 `CanonicalIterator` and 3 `UnicodeString` destructor (`D0`/`D1`/`D2`) exports are unverified on a console and follow ICU 78.1 [caniter.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/caniter.cpp) and [unistr.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unistr.cpp) over bundled Unicode 17 NFD/NFC data rather than console ICU 68 Unicode 13 tables. `permute` keeps ICU 68.2's 4-parameter symbol (`PermuteDepthLimit` 8) and `getEquivalents2` caps at `ResultLimit` (4096). Returned/`Hashtable` strings carry an 11-slot `UnicodeString` vtable (remaining 8 virtuals stubbed) and guest heap buffers. Invalid pointers throw `std::invalid_argument` preserving `errno`. Closes when: compared with the console.
