# libSceFont

## add Functional

- [sceFontWritingRefersRenderStepCharacter output pointer check](../../../core/libs/prx/libSceFont/src/Text.cpp) (libSceFont) - write `pLetterStep` through `CopyOutGuest` (`GuestCopyOut_nid_no_patch` preserving `errno`) and return `nullptr` without consuming the current character if `pLetterStep` is unwritable; console behavior on faulted pointers is unverified.
