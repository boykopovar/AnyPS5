# libSceFreeTypeOt

## add Functional

- [FT_Outline_Get_Orientation](../../../core/libs/prx/libSceFreeTypeOt/src/OutlineTransform.cpp) (libSceFreeTypeOt) - console behavior and prototype remain unverified. Uses the 2.4.11 [unshifted winding rule](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/ftoutln.c#L1002-L1048), the version reported on console in [#15865](https://github.com/boykopovar/AnyPS5/pull/15865). Nonpositive signed point counts return TrueType. Positive point counts with no contours return None. The guest wrapper checks readability and contour indices and throws for signed 64-bit overflow.
