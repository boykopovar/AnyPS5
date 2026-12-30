# libSceFont

## add Functional

- [Integer font sizes](../../../core/libs/prx/libSceFont/include/FontFreeType.hpp) (libSceFont, libSceFontFt) - glyph metrics, kerning, layouts, font metrics and rendering of a TrueType face whose `head` flags ask for an integer ppem (bit 3) use the scale of the rounded ppem, also without hinting, as [2.4.11](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/truetype/ttobjs.c#L1145-L1213) does; the bundled 2.15.0 keeps the fractional scale for unhinted loads. The version is that of `libSceFreeTypeOl`, which [firmware 13.42's module](https://github.com/boykopovar/AnyPS5/pull/9646#issuecomment-6405909027) stores in `FT_New_Library` and which [ran with its libSceFontFt](https://github.com/boykopovar/AnyPS5/pull/10892#issuecomment-6415399922). The results are compared with a stock 2.4.11 build, not with a console.
