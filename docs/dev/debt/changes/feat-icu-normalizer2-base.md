# libSceIcu

## add Functional

- [Normalizer2 base exports](../../../core/libs/prx/libSceIcu/Normalizer2Object.cpp) (libSceIcu) - the five remaining `icu_68::Normalizer2` base exports (`D0Ev`, `D1Ev`, `D2Ev`, `getRawDecomposition`, `normalizeUTF8`) follow ICU 78.1 [normalizer2.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/normalizer2.cpp) over host `icu::Normalizer2` objects and three-slot guest `ByteSink` vtables, using bundled Unicode 17 normalization data rather than the console's ICU 68 tables. Null receivers, null `ByteSink`/`UnicodeString` pointers, negative `StringPiece` lengths, and inaccessible guest memory throw `std::invalid_argument` preserving `errno`. Unverified on a console. Closes when: compared with the console.
