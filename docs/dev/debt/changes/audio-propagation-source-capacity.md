# libSceAudioPropagation

## change [sceAudioPropagationSourceQueryInfo]

- [sceAudioPropagationSourceQueryInfo](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) returns the source system handle, the path capacity (6 for reflection order 1, 36 for order 2) and the values last stored by `SourceSetAttributes` for attribute ids 0-3; the defaults are the `ResetAttributes` fill values. The first-order capacity follows a [console probe](https://github.com/boykopovar/AnyPS5/discussions/1504#discussioncomment-19889844), the second-order capacity the system memory sizing. As [#31020](https://github.com/boykopovar/AnyPS5/pull/31020) measured on firmware 13.40, the fourth word of id 0 is returned at offset 20, the direction of id 1 is normalized and the word at offset 76 is 1. The fourth word of id 1 is ignored, and the word at offset 36 is written as zero. An unwritable non-null output returns `ErrorNullPointer`, a host-safety choice not measured on the console.
