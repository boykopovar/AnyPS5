# libSceIcu

## add Functional

- [utext_openUTF8](../../../core/libs/prx/libSceIcu/UTextUtf8.cpp) (libSceIcu) - adapts the bundled [ICU UTF-8 provider](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/utext.cpp) to the guest dispatch table. The focused guest test checks native byte positions, malformed sequences, extraction and clone ownership. The export has not been tested on console firmware.
