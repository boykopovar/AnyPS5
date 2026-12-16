# libSceFreeTypeOt

## change [FT_Sin, FT_Tan, FT_Vector_Unit, FT_Outline_Get_Orientation, FT_Outline_Copy, FT_Outline_Decompose]

- [FT_Outline_Get_Orientation, FT_Outline_Copy, FT_Outline_Decompose](../../../core/libs/prx/libSceFreeTypeOt/CMakeLists.txt) (libSceFreeTypeOt) - built from the 2.13.3-based libSceFreeType sources; the provider reports 2.4.11 (see the outline entry above). Against [2.4.12](https://github.com/freetype/freetype/blob/cecf93ef90c6/src/base/ftoutln.c): `FT_Outline_Copy` returns `Invalid_Outline`, not `Invalid_Argument`, for a null outline; `FT_Outline_Get_Orientation` returns `FT_ORIENTATION_NONE` for a zero-width or zero-height box and beyond ±0x1000000, and shifts coordinates rather than differences; counts of 0x8000 or more are not negative `short`s. 2.4.11 does not shift the area.

## add Functional

- [FT_Cos, FT_Sin, FT_Tan, FT_Vector_Unit, FT_Angle_Diff](../../../core/libs/prx/libSceFreeTypeOt/src/Polar.cpp) (libSceFreeTypeOt) - console prototypes are unverified, none was called on a console, and FT_Cos and FT_Angle_Diff are absent from the 3.20 inventory. They follow 2.4.11 [fttrigon.c](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/fttrigon.c) with the CORDIC of the FT_Vector polar calls and 64-bit angles reduced by whole half turns; FT_Tan divides with the `FT_LONG64` [FT_DivFix](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/ftcalc.c#L231-L250), whose quotient is cut to 32 bits near ±90 degrees. A complement in FT_Sin or a difference in FT_Angle_Diff that overflows a signed 64-bit `FT_Angle` throws.
