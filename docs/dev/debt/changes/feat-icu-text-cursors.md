# libSceIcu

## add Functional

- [Implement UnicodeString unescapeAt and ICU whitespace scanning](../../../core/libs/prx/libSceIcu/UnicodeStringHash.cpp) uses the bundled [ICU 78.1](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/util.cpp). Negative skipWhitespace offsets throw because the behavior before the beginning of the text is unknown. The guest ABI and results have not been compared with the console. Closes when: verified on PS5.
