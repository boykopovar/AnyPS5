# libSceIcu

## change [ICU numbering system exports]

- [ICU numbering system exports](../../../core/libs/prx/libSceIcu/NumberingSystem.cpp) run on [ICU 78.1](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/i18n/unumsys.cpp) and its numbering-system and locale data, whereas older firmware such as 3.20 used ICU 68.2. A null locale uses the guest default locale. Null handles to `unumsys_getName` and `unumsys_isAlgorithmic`, null or inaccessible `UErrorCode` pointers, and inaccessible locale or name strings fault; a foreign or closed handle throws `NotImplemented_nid_no_patch`. Console ABI and behavior remain unverified. Closes when: compared with a console.
