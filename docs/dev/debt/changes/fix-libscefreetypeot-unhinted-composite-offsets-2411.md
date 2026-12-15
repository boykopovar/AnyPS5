# libSceFreeTypeOt

## add Functional

- [FT_Load_Glyph and FT_Load_Char component offsets](../../../core/libs/prx/libSceFreeTypeOt/src/LoadGlyph.cpp) (libSceFreeTypeOt, NIDs `M156RuYoUbU`, `wPQ0rMK4-JU`) - console results are unverified. With `FT_LOAD_NO_HINTING` on a TrueType face they round the scaled offsets of components flagged `ROUND_XY_TO_GRID` to whole pixels as [2.4.11](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/truetype/ttgload.c#L1103-L1117) does, where the bundled 2.15.0 rounds them only in hinted loads, and recompute the metrics from the moved outline before transform and rendering. The bundled result stays for tricky faces loaded without `FT_LOAD_NO_AUTOHINT`, active variations, components placed by matching points, scaled offsets, composites under a scaled component, `COLR` layers loaded with `FT_LOAD_COLOR`, and trees over 65535 component records or points.
