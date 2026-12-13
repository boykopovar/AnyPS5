# libSceIcu

## add Functional

- [ParsePosition](../../../core/libs/prx/libSceIcu/ParsePositionObject.cpp) (libSceIcu) - the four `icu_68::ParsePosition` exports (`D0Ev`, `D1Ev`, `D2Ev`, `clone`) follow ICU 78.1 [parsepos.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/parsepos.cpp) over the 16-byte `UObject` + `index` + `errorIndex` layout and guest `uprv_malloc`/`uprv_free` heap (`UErrorCode` unavailable; `clone` returns `nullptr` on allocation failure). Null input in `clone` throws `std::invalid_argument` preserving `errno`. Unverified on a console. Closes when: compared with the console.
