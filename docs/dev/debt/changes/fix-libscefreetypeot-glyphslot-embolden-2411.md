# libSceFreeTypeOt

## change [FT_Open_Face, FT_GlyphSlot_Oblique and FT_GlyphSlot_Embolden]

- [FT_Open_Face and FT_GlyphSlot_Oblique](../../../core/libs/prx/libSceFreeTypeOt/ForwardExports.cpp) (`OeNH41MA2Vs`, `wBKAYO7yEXw`) resolve to the libSceFreeType wrappers, like this module's other face and glyph-slot exports, so the console's prototypes for this provider are assumed to be FreeType's public ones, unverified for the provider's version. Results, limits and throws are those of [the libSceFreeType wrappers](libSceFreeType.md) over the bundled FreeType 2.15.0, not of the provider's dated 2.4.11-2.4.12 code, and are not compared with a console.

## add Functional

- [FT_GlyphSlot_Embolden](../../../core/libs/prx/libSceFreeTypeOt/src/Synth.cpp) (libSceFreeTypeOt, NID `73vg+nRH68g`) - the console prototype and results are unverified. It follows 2.4.11 [ftsynth.c](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/ftsynth.c#L84-L150) on the native slot behind the guest slot and copies it back, so later calls keep the result: strength `FT_MulFix(units_per_EM, y_scale) / 24` in both directions, outlines through this module's 2.4.11 `FT_Outline_EmboldenXY`, `horiBearingY` unchanged. Bitmap strengths are rounded to whole pixels as in 2.4.11, but the bundled `FT_Bitmap_Embolden` grows the bitmap: it zeroes the bytes it adds (2.4.11 leaves them uninitialized), converts 2- and 4-bit bitmaps to 8 bits with another alignment and leaves BGRA unchanged. A null slot is ignored as before; a strength product past signed 64 bits (left by a failed size request) and a coordinate outside a 32-bit native `FT_Pos` throw.
