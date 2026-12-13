# libSceIcu

## add Functional

- [StringPair](../../../core/libs/prx/libSceIcu/StringPair.cpp) (libSceIcu) - the four `icu_68::StringPair` exports (`create`, `C1`, `C2`, `isBogus`) follow ICU 78.1 [serv.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/serv.cpp), allocating 128-byte guest pairs via `uprv_malloc_nid_postfix` with checked guest `UnicodeString` marshaling. Null pointers or inaccessible guest memory throw `std::invalid_argument` preserving `errno`. Unverified on a console. Closes when: compared with the console.
