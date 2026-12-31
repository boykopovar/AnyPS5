# libSceFreeType

## change [FT_Outline_Embolden]

- [FT_Outline_Embolden](../../../core/libs/prx/libSceFreeType/src/OutlineTransform.cpp) (libSceFreeType) - console signature is unverified; the adapter follows bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftoutln.c) with LP64 64-bit arithmetic on every host, on a copy of the guest outline with the points published back. Strengths -1, 0 and 1 are no-ops and return before point conversion; null outlines, and outlines whose record or point, tag or contour arrays are unreadable or whose points are unwritable, return `Invalid_Outline` without writing; the console's result for unreadable outlines is unmeasured. Guest strengths and coordinates outside a 32-bit host's `FT_Pos` range are computed in 64 bits, matching the Linux LP64 result; `FT_MulFix` follows upstream wrapping product and rounding, and other signed 64-bit overflow throws before publishing

## change [FT_Outline_EmboldenXY]

- [FT_Outline_EmboldenXY](../../../core/libs/prx/libSceFreeType/src/OutlineTransform.cpp) (libSceFreeType) - console signature is unverified; the adapter follows bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftoutln.c) with LP64 64-bit arithmetic on every host, on a copy of the guest outline with the points published back. Both strengths truncating to zero after division by two return before point conversion; null outlines, and outlines whose record or point, tag or contour arrays are unreadable or whose points are unwritable, return `Invalid_Outline` without writing; the console's result for unreadable outlines is unmeasured. Wide guest strengths and coordinates are computed in 64 bits, matching Linux LP64; `FT_MulFix` follows upstream wrapping product and rounding, and other signed 64-bit overflow throws before publishing. The 2.15.0 orientation area wraps; 2.13.3 rejects outlines outside ±0x1000000

## change [FT_Outline_Transform]

- [FT_Outline_Transform](../../../core/libs/prx/libSceFreeType/src/OutlineTransform.cpp) (libSceFreeType) - console signature is unverified; the adapter follows bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftoutln.c) with LP64 64-bit `FT_MulFix` on every host, on a copy of the guest outline with the transformed points published back. Guest points and matrix components outside a 32-bit host's `FT_Pos` range are computed in 64 bits, matching the Linux LP64 result; `FT_MulFix` follows upstream wrapping product and rounding, and other signed 64-bit overflow throws before publishing. An unreadable outline record, matrix or outline array, or unwritable points, leave the outline unchanged; the console's response is unmeasured

## change [FT_Outline_Copy]

- [FT_Outline_Copy](../../../core/libs/prx/libSceFreeType/src/OutlineOrientation.cpp) (libSceFreeType) - compatibility with the console FreeType build and its errors is unverified. The LP64 guest adapter follows the unsigned counts and copy contract of bundled [FreeType 2.13.3](https://github.com/freetype/freetype/blob/42608f77f20749dd6ddc9e0536788eaad70ea4b5/src/base/ftoutln.c). An unreadable source or target record, unreadable source arrays or unwritable target arrays return `Invalid_Outline` before anything is written; the console's result for them is unmeasured.

## change [FT_Outline_Get_Orientation]

- [FT_Outline_Get_Orientation](../../../core/libs/prx/libSceFreeType/src/OutlineOrientation.cpp) (libSceFreeType) - console ABI/version and large-outline equivalence are unverified. The adapter follows bundled [FreeType 2.13.3](https://github.com/freetype/freetype/blob/42608f77f20749dd6ddc9e0536788eaad70ea4b5/src/base/ftoutln.c) with the existing unsigned guest counts and an LP64 area accumulator, including on Windows. An unreadable outline record, a null or unreadable point array, a null or unreadable contour array with contours, or a contour end at or past `n_points` throws; the console's result for those inputs is unmeasured.
