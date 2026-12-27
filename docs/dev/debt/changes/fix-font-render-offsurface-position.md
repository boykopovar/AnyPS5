# libSceFont

## add Unknown function info

- [sceFontRenderCharGlyphImage, Horizontal and Vertical positions](../../../core/libs/prx/libSceFont/src/Layout.cpp) (libSceFont) - a pen position outside the 32-bit integer range is limited to its ends and a NaN one to the lowest, so the glyph falls outside the surface and nothing is written; what the console draws or returns for such a position is not measured.
