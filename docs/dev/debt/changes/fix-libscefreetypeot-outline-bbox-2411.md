# libSceFreeTypeOt

## add Functional

- [FT_Outline_Get_BBox](../../../core/libs/prx/libSceFreeTypeOt/src/OutlineTransform.cpp) (libSceFreeTypeOt, NID `0Aal-TIC4so`) - the console prototype is unverified and no result was measured on a console. The box follows 2.4.11 [ftbbox.c](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/ftbbox.c) with the FT_LONG64 `FT_MulFix`, `FT_DivFix` and `FT_MulDiv`: it starts from the first point even when that point is off the curve, conic peaks use that version's `FT_MulDiv` formula and cubic peaks its `FT_SqrtFixed` roots, not the 2.13.3 bisection of the libSceFreeType wrapper. The contour walk is the 2.13.3-based `FT_Outline_Decompose` built into this module. Counts are unsigned 16-bit as in the libSceFreeType wrapper, not 2.4.11 `short`, and null, unreadable and unwritable pointers keep that wrapper's handling. Signed 64-bit overflow, which coordinates from about 2^31 reach, throws.
