# libSceFont

## add Functional

- [sceFontSupportGlyphs guest table](../../../core/libs/prx/libSceFont/src/Library.cpp) (libSceFont) - returning SCE_FONT_ERROR_INVALID_PARAMETER with caller errno preserved when the six-byte tag prefix of a non-null support table cannot be read is a host-safety fallback; whether the console faults or returns an argument error on unmapped memory is unmeasured.
