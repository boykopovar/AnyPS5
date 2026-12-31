# libSceFont

## add Functional

- [sceFontRenderCharGlyphImage, sceFontRenderCharGlyphImageHorizontal, sceFontRenderCharGlyphImageVertical, sceFontGlyphRenderImage and sceFontGlyphRenderImageHorizontal](../../../core/libs/prx/libSceFont/src/Layout.cpp) (libSceFont) - a successful render builds glyph metrics and the render result locally and copies both out together. A non-null metrics or result pointer that is unmapped, read-only or page-straddling calls `GuestFault_nid_no_patch` named for the export, and neither output is written. Null metrics or result still return `SCE_FONT_ERROR_INVALID_PARAMETER`, and failure paths still clear through `ClearRenderOutputs`. Whether the console faults on those inaccessible outputs is unmeasured.
