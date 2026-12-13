# libSceIcu

## add Functional

- [FilteredNormalizer2 object methods](../../../core/libs/prx/libSceIcu/FilteredNormalizer2Object.cpp) (libSceIcu) - the twelve remaining `icu_68::FilteredNormalizer2` exports follow ICU 78.1 [filterednormalizer2.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/filterednormalizer2.cpp) over host `FilteredNormalizer` objects and bundled Unicode 17 data rather than console ICU 68 tables. Non-null `Edits*` in `normalizeUTF8` sets `U_UNSUPPORTED_ERROR`. Null/non-filtered normalizers, null or inaccessible guest arguments, negative UTF-8 lengths, and invalid span conditions throw `std::invalid_argument` preserving `errno`. Unverified on a console. Closes when: compared with the console.
