# libSceIcu

## add Functional

- [Replaceable and SymbolTable](../../../core/libs/prx/libSceIcu/ReplaceableAndSymbolTable.cpp) (libSceIcu) - the eight `icu_68::Replaceable` (`D0`/`D1`/`D2`, `hasMetaData`, `clone`) and `icu_68::SymbolTable` (`D0`/`D1`/`D2`) base exports follow ICU 78.1 [unistr.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unistr.cpp) and [uniset.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/uniset.cpp) and free deleting-destructor objects via `uprv_free_nid_postfix`. Null `this` arguments on `hasMetaData` and `clone` throw `std::invalid_argument` preserving `errno`. Unverified on a console. Closes when: compared with the console.
