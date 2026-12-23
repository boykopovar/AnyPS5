# libSceFont

## add Functional

- [macOS system font substitutions](../../../core/libs/prx/libSceFont/src/SystemFont.cpp) differ from the console's fonts in metrics and coverage, and a macOS version that names its font files or orders the faces in its collections differently still requires a runtime font directory: the names and the order were read on macOS 26 and 27. The faces come from `/System/Library/Fonts` and its `Supplemental` directory when the runtime font directory lacks one and `ANYPS5_SYSTEM_FONTS` is unset or empty.
