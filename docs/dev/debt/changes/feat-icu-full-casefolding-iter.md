# libSceIcu

## add Functional

- [FullCaseFoldingIterator](../../../core/libs/prx/libSceIcu/FullCaseFoldingIterator.cpp) (libSceIcu) - the three `icu_68::FullCaseFoldingIterator` exports (`C1`, `C2`, `next`) follow ICU 78.1 [ucase.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ucase.cpp) using Unicode 17 unfold tables in `icu_common` and marshal full-folding `UnicodeString` results safely into guest memory. Null or invalid iterator state throws `std::invalid_argument` preserving `errno`. Unverified on a console. Closes when: compared with the console.
