# libSceFont

## add Functional

- [Glyph rendering surface and style frame](../../../core/libs/prx/libSceFont/src/Render.cpp) (libSceFont) - `sceFontRenderCharGlyphImage`, its horizontal and vertical forms and `sceFontGlyphRenderImage` read the caller's `FontRenderSurface` and style frame through checked copies. An unreadable surface or frame, or a surface `sceFontRenderCharGlyphImage` cannot write the baseline to, returns `SCE_FONT_ERROR_INVALID_PARAMETER`; the console's result for it is not measured.
