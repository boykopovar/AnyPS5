# libSceIcu

## add Functional

- [PatternProps](../../../core/libs/prx/libSceIcu/PatternProps.cpp) (libSceIcu) - 8 exports have no console ABI or behavior verification. They follow ICU 68.2's [patternprops.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/patternprops.cpp); the character properties come from the bundled ICU, whose table is the same. Text, a string or a length that cannot be read or written throws. Closes when: compared with the console.
