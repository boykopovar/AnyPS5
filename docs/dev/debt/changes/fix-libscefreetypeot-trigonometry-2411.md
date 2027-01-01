# libSceFreeTypeOt

## change [FT_Sin, FT_Tan, FT_Vector_Unit, FT_Outline_Get_Orientation, FT_Outline_Copy, FT_Outline_Decompose]

- [FT_Outline_Copy, FT_Outline_Decompose](../../../core/libs/prx/libSceFreeTypeOt/CMakeLists.txt) (libSceFreeTypeOt) - built from the 2.13.3-based libSceFreeType sources. The provider reports 2.4.11. The shared copy returns `Invalid_Outline` for null outlines; 2.4.11 [ftoutln.c](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/ftoutln.c#L390-L416) returns `Invalid_Argument`. Counts of 0x8000 or more are interpreted as unsigned by the shared wrappers.

## add Functional

- [FT_Cos, FT_Sin, FT_Tan, FT_Vector_Unit, FT_Angle_Diff](../../../core/libs/prx/libSceFreeTypeOt/src/Polar.cpp) (libSceFreeTypeOt) - console prototypes are unverified, none was called on a console, and FT_Cos and FT_Angle_Diff are absent from the 3.20 inventory. They follow 2.4.11 [fttrigon.c](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/fttrigon.c) with the CORDIC of the FT_Vector polar calls and 64-bit angles reduced by whole half turns; FT_Tan divides with the `FT_LONG64` [FT_DivFix](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/ftcalc.c#L231-L250), whose quotient is cut to 32 bits near ±90 degrees. A complement in FT_Sin or a difference in FT_Angle_Diff that overflows a signed 64-bit `FT_Angle` throws.
