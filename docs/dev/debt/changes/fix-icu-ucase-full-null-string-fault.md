# libSceIcu

## change [Internal case properties]

- [Internal case properties](../../../core/libs/prx/libSceIcu/CaseProperties.cpp): the 12 `ucase_*` exports are unverified on a console. Their NIDs are ICU 68 names (see older callable exports); prototypes follow ICU 78.1 [ucase.h](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ucase.h), unchanged from ICU 68.2 for these functions. Results come from ICU 78.1's compiled-in Unicode 17.0 case tables, so mappings changed since Unicode 13.0 can differ from an ICU 68 module. Case locale numbers follow ICU 78.1 `UCASE_LOC_*`, including `UCASE_LOC_ARMENIAN` (6), whose console support is unverified. Guest context iterators are called through a host trampoline. Closes when: compared with the console.
