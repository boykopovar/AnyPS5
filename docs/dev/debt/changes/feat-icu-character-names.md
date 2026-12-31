# libSceIcu

## add Character names

- [Character names](../../../core/libs/prx/libSceIcu/CharacterNames.cpp) are unverified on a console. `u_charName`, `u_charFromName`, `u_enumCharNames`, `uprv_getMaxCharNameLength` and `uprv_getCharNameCharacters` forward to ICU 78.1 [unames.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unames.cpp) over the `unames.icu` built into the ICU data, so names follow Unicode 17.0 rather than the console module's data version. Prototypes follow ICU 78.1 `uchar.h` and `uprops.h`; the `USetAdder` layout and the use of only its `add` member follow ICU 78.1 `uset_imp.h`. A negative name choice reports `U_ILLEGAL_ARGUMENT_ERROR`, which ICU only does where the enum is unsigned. Guest name and set callbacks are called through host trampolines. A null `UErrorCode` and a null adder throw `std::invalid_argument`; ICU returns or dereferences. Closes when: compared with the console.
