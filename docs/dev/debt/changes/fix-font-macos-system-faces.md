# libSceFont

## add Functional

- [macOS system font substitutions](../../../core/libs/prx/libSceFont/src/SystemFont.cpp) use the faces macOS installs in `/System/Library/Fonts` and its `Supplemental` directory (Arial, Courier New, Tahoma, Hiragino Sans, Hiragino Sans GB and Apple SD Gothic Neo) when the runtime font directory lacks a face and `ANYPS5_SYSTEM_FONTS` is unset or empty. The substitute faces differ from the console in metrics and coverage. The file names and the face order inside the collections were read on macOS 26 and 27; a macOS version that names them otherwise still requires a runtime font directory.
