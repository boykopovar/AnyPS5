# libSceFont

## add Unknown function info

- [sceFontRenderCharGlyphImage, Horizontal and Vertical positions](../../../core/libs/prx/libSceFont/src/Layout.cpp) (libSceFont) - a pen position beyond +-2^32 is limited to that value and a NaN one to -2^32, so the glyph falls outside the surface and nothing is written; what the console draws or returns for such a position is not measured.
