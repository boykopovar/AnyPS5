# libSceFreeTypeOt

## add Functional

- [FT_Load_Glyph and FT_Load_Char](../../../core/libs/prx/libSceFreeTypeOt/src/LoadGlyph.cpp) (libSceFreeTypeOt, NIDs `M156RuYoUbU`, `wPQ0rMK4-JU`) - console prototypes and results are unverified. They call the libSceFreeType wrappers, then follow 2.4.11 [ftobjs.c](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/ftobjs.c#L564-L804), which has no `ft_glyphslot_preset_bitmap` step: a load that ends without a bitmap keeps the slot bitmap `ft_glyphslot_clear` left, with zero size, pitch, pixel mode and position and the previous `num_grays`. Loaded bitmaps keep the bundled 2.15.0 values, so embedded strikes report a `num_grays` from their bit depth and monochrome rendering reports 256, where 2.4.11 keeps the previous value. Null faces behave as before.
