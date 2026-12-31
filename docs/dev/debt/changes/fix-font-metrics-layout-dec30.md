# libSceFont

## add Functional

- [Integer font sizes](../../../core/libs/prx/libSceFont/include/FontFreeType.hpp) (libSceFont, libSceFontFt) - glyph metrics, kerning, layouts, font metrics and rendering of a TrueType face whose `head` flags ask for an integer ppem (bit 3) use the scale of the rounded ppem, also without hinting, as [2.4.11](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/truetype/ttobjs.c#L1145-L1213) does; the bundled 2.15.0 keeps the fractional scale for unhinted loads. The version is that of `libSceFreeTypeOl`, which [firmware 13.42's module](https://github.com/boykopovar/AnyPS5/pull/9646#issuecomment-6405909027) stores in `FT_New_Library` and which [ran with its libSceFontFt](https://github.com/boykopovar/AnyPS5/pull/10892#issuecomment-6415399922). The results are compared with a stock 2.4.11 build, not with a console.
- [Composite glyphs](../../../core/libs/prx/libSceFont/src/Layout.cpp) (libSceFont) - measured, drawn and outlined TrueType composites round the offsets of components with `ROUND_XY_TO_GRID` to whole pixels, as [2.4.11](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/truetype/ttgload.c#L1103-L1117) does in unhinted loads. The [rules](../../../core/libs/prx/libSceFreeType/src/ClassicTrueType.cpp) are shared with libSceFreeTypeOt, with the same exceptions: variations, components placed by matching points or scaled offsets, composites under a transformed component and trees beyond the walk's limits keep the bundled 2.15.0 position. Compared with a stock 2.4.11 build, not with a console.

# libSceFontFt

## add Functional

- [Vertical maximum advance](../../../core/libs/prx/libSceFontFt/src/Driver.cpp) (libSceFontFt) - `sceFontGetFontMetrics` form 4 of a font without vertical metrics takes `maxAdvance` from the `hhea` line height, also when `OS/2` sets `USE_TYPO_METRICS`, as [2.4.11](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/sfnt/sfobjs.c#L1019-L1053) does; the bundled 2.15.0 takes the `sTypo` line height. Compared with a stock 2.4.11 build, not with a console.
