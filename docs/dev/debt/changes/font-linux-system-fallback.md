# libSceFont

## add Functional

- [Linux system font substitutions](../../../core/libs/prx/libSceFont/src/SystemFont.cpp) use the installed Noto faces in the Debian, Ubuntu and Arch package directories and Noto Sans CJK in the Fedora `google-noto-sans-cjk-fonts` directory when the runtime font directory lacks a face and `ANYPS5_SYSTEM_FONTS` is unset or empty. The substitute faces differ from the console in metrics and coverage. Other package layouts and faces unavailable at those paths still require a runtime font directory.
