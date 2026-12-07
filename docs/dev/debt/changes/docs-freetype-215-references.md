# libSceFreeType

## change [FT_Get_Track_Kerning]

- [FT_Get_Track_Kerning](../../../core/libs/prx/libSceFreeType/src/TrackKerning.cpp) (libSceFreeType) - console signature and errors are unverified; the adapter follows bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftobjs.c) with an LP64 point size and result, and leaves the result untouched on error. A point size outside the host `FT_Fixed` range throws on Windows, where the native type is 32 bits

## change [FT_Get_Var_Blend_Coordinates]

- [FT_Get_Var_Blend_Coordinates](../../../core/libs/prx/libSceFreeType/src/Variations.cpp) (libSceFreeType) - console signature is unverified; the adapter forwards to bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftmm.c). The LP64 variation structures are the native ones, so a host with a 32-bit `FT_Long` (Windows) throws where a structure is returned; coordinates are converted element by element and a value outside the host `FT_Fixed` range throws there

## change [FT_Set_MM_Design_Coordinates]

- [FT_Set_MM_Design_Coordinates](../../../core/libs/prx/libSceFreeType/src/Variations.cpp) (libSceFreeType) - console signature is unverified; the adapter forwards to bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftmm.c). The LP64 variation structures are the native ones, so a host with a 32-bit `FT_Long` (Windows) throws where a structure is returned; coordinates are converted element by element and a value outside the host `FT_Fixed` range throws there

## change [FT_Get_Sfnt_Table]

- [FT_Get_Sfnt_Table](../../../core/libs/prx/libSceFreeType/src/SfntTable.cpp) (libSceFreeType) - console signature is unverified; the adapter returns the bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftobjs.c) table pointer unchanged, so the guest reads the native structures, whose public layouts match the console's LP64 ones only with a 64-bit `FT_Long`. On a host with a 32-bit `FT_Long` (Windows) the adapter instead copies the native table into an LP64 record held by the guest face, widening `FT_Long`, `FT_ULong` and `FT_Fixed` fields with C conversion (sign-extended or zero-extended); the record is refreshed on every call, so guest writes to it are not seen by FreeType and are overwritten by the next call, and the `hhea`/`vhea` metric pointers stay the native ones. The tables belong to the face and live as long as it does

## change [FT_GlyphSlot_Oblique]

- [FT_GlyphSlot_Oblique](../../../core/libs/prx/libSceFreeType/Export.cpp) (libSceFreeType) - console signature is unverified; the adapter follows bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftsynth.c), applying the shear to the native outline after copying in the guest slot's point changes and republishing the slot. A guest outline coordinate outside the host `FT_Pos` range throws on Windows, where the native type is 32 bits

## change [FT_GlyphSlot_Own_Bitmap]

- [FT_GlyphSlot_Own_Bitmap](../../../core/libs/prx/libSceFreeType/src/Bitmap.cpp) (libSceFreeType) - console signature and errors are unverified; the adapter follows bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftbitmap.c) and republishes the guest slot bitmap after the native copy. The copy is owned by the native slot and released with the face

## change [FT_Bitmap_Embolden]

- [FT_Bitmap_Embolden](../../../core/libs/prx/libSceFreeType/src/Bitmap.cpp) (libSceFreeType) - console signature and errors are unverified; the adapter follows bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftbitmap.c) with LP64 strengths. A strength outside the host `FT_Pos` range throws on Windows, where the native type is 32 bits. The bitmap buffer is reallocated by the native library, so it must come from `FT_Bitmap_Copy`, `FT_Bitmap_Convert` or a glyph slot, as in the native API

## change [FT_Library_SetLcdFilter]

- [FT_Library_SetLcdFilter](../../../core/libs/prx/libSceFreeType/src/LcdFilter.cpp) (libSceFreeType) - the bundled FreeType 2.15.0 is built without `FT_CONFIG_OPTION_SUBPIXEL_RENDERING`, so the call returns `FT_Err_Unimplemented_Feature` as in [ftlcdfil.c](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftlcdfil.c) and no filter takes effect; whether the console library enables subpixel rendering and its signature are unverified

## change [FT_Remove_Module]

- [FT_Remove_Module](../../../core/libs/prx/libSceFreeType/src/ModuleManagement.cpp) (libSceFreeType) - console signature is unverified; the adapter forwards to bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftobjs.c). The module and renderer handles are native objects owned by the library; the guest treats them as opaque and they are invalid after `FT_Remove_Module` or `FT_Done_FreeType`

## change [FT_Face_SetUnpatentedHinting]

- [FT_Face_SetUnpatentedHinting](../../../core/libs/prx/libSceFreeType/src/FaceCompat.cpp) (libSceFreeType) - console signature is unverified; the adapter forwards to bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftpatent.c), where the call is deprecated, ignores the value and always returns false

## change [FT_Face_CheckTrueTypePatents]

- [FT_Face_CheckTrueTypePatents](../../../core/libs/prx/libSceFreeType/src/FaceCompat.cpp) (libSceFreeType) - console signature is unverified; the adapter forwards to bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftpatent.c), where the call is deprecated and always returns false

## change [FT_Get_Font_Format]

- [FT_Get_Font_Format](../../../core/libs/prx/libSceFreeType/src/FaceCompat.cpp) (libSceFreeType) - console signature is unverified; the adapter forwards to bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftobjs.c). The returned string is static native storage, valid for the life of the process

## change [FT_Library_Version and FT_Get_TrueType_Engine_Type]

- [FT_Library_Version and FT_Get_TrueType_Engine_Type](../../../core/libs/prx/libSceFreeType/src/BuildInfo.cpp) have no console ABI or build-option verification. They query the native library backing the guest handle, following bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftobjs.c); the version therefore describes that backend, not an identified console release. A null library yields version 0.0.0 and engine type NONE.

## change [FT_Stroker_New]

- [FT_Stroker_New](../../../core/libs/prx/libSceFreeType/src/Stroker.cpp) (libSceFreeType) - console signature is unverified; the adapter forwards to bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftstroke.c). The returned stroker is a native object allocated through the guest library; the guest treats it as an opaque handle

## change [FT_Stroker_Done]

- [FT_Stroker_Done](../../../core/libs/prx/libSceFreeType/src/Stroker.cpp) (libSceFreeType) - console signature is unverified; the adapter forwards to bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftstroke.c). The handle must come from `FT_Stroker_New` and is released by the native library

## change [FT_Stroker_BeginSubPath]

- [FT_Stroker_BeginSubPath](../../../core/libs/prx/libSceFreeType/src/Stroker.cpp) (libSceFreeType) - console signature is unverified; the adapter forwards to bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftstroke.c). A guest coordinate outside the host `FT_Pos` range throws on Windows, where the native type is 32 bits

## change [FT_Stroker_LineTo]

- [FT_Stroker_LineTo](../../../core/libs/prx/libSceFreeType/src/Stroker.cpp) (libSceFreeType) - console signature is unverified; the adapter forwards to bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftstroke.c). A guest coordinate outside the host `FT_Pos` range throws on Windows, where the native type is 32 bits

## change [FT_Stroker_Set]

- [FT_Stroker_Set](../../../core/libs/prx/libSceFreeType/src/Stroker.cpp) (libSceFreeType) - console signature is unverified; the adapter forwards to bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftstroke.c). A radius or miter limit outside the host `FT_Pos` range throws on Windows, where the native type is 32 bits

## change [FT_Stroker_Rewind]

- [FT_Stroker_Rewind](../../../core/libs/prx/libSceFreeType/src/Stroker.cpp) (libSceFreeType) - console signature is unverified; the adapter forwards to bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftstroke.c). The call keeps the radius, cap and join set by `FT_Stroker_Set`

## change [FT_Stroker_ConicTo]

- [FT_Stroker_ConicTo](../../../core/libs/prx/libSceFreeType/src/Stroker.cpp) (libSceFreeType) - console signature is unverified; the adapter forwards to bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftstroke.c). A guest coordinate outside the host `FT_Pos` range throws on Windows, where the native type is 32 bits

## change [FT_Stroker_CubicTo]

- [FT_Stroker_CubicTo](../../../core/libs/prx/libSceFreeType/src/Stroker.cpp) (libSceFreeType) - console signature is unverified; the adapter forwards to bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftstroke.c). A guest coordinate outside the host `FT_Pos` range throws on Windows, where the native type is 32 bits

## change [FT_Get_Sfnt_Name_Count, FT_Get_Sfnt_Name]

- [FT_Get_Sfnt_Name_Count, FT_Get_Sfnt_Name](../../../core/libs/prx/libSceFreeType/src/Names.cpp) (libSceFreeType) - console signatures, record layout and errors are unverified; the adapter follows bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftsnames.c) and assumes the public LP64 `FT_SfntName` layout (24 bytes, string pointer at 8, byte length at 16). Strings retain their original encoding, borrow native face storage and remain valid only while the face is alive

## change [FT_Cos, FT_Sin, FT_Tan, FT_Vector_Unit and FT_Angle_Diff]

- [FT_Cos, FT_Sin, FT_Tan, FT_Vector_Unit and FT_Angle_Diff](../../../core/libs/prx/libSceFreeType/src/Trigonometry.cpp) (libSceFreeType) - console ABI/version and CORDIC equivalence are unverified; the LP64 adapter follows bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/fttrigon.c). Tangent retains the 64-bit quotient near poles instead of Windows FT_Long truncation. Angle differences whose signed 64-bit subtraction overflows throw; the bundled source's subtraction is undefined there.

## change [FT_New_Memory and FT_Done_Memory]

- [FT_New_Memory and FT_Done_Memory](../../../core/libs/prx/libSceFreeType/src/MemoryRecord.cpp) (libSceFreeType) - console behaviour is unverified. The argument-less creation, callback wiring and record destruction follow [FreeType 2.4.12](https://github.com/freetype/freetype/blob/cecf93ef90c660a8b0b45e5adbbfb5ea443fb6b9/src/base/ftsystem.c#L286-L317) and bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftsystem.c), which agree on this interface; the callbacks wrap the host allocator instead of the console's system layer. Records not created by this adapter are destroyed the same way the bundled source destroys them and their lifetime remains the caller's contract. The matching inventory helper in the distinct physical `libSceFreeTypeOt` provider still throws.

## change [FT_Glyph_Get_CBox]

- [FT_Glyph_Get_CBox](../../../core/libs/prx/libSceFreeType/src/Glyph.cpp) (libSceFreeType) - console ABI and rounding equivalence are unverified; registered bitmap/outline glyphs follow bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftglyph.c). A non-null class on unregistered glyph storage, or a changed non-null class pointer, throws. Bitmap bearings whose signed 32-bit multiplication by 64 overflows throw; the bundled source's expression is undefined there.

## change [FT_Get_SubGlyph_Info]

- [FT_Get_SubGlyph_Info](../../../core/libs/prx/libSceFreeType/Export.cpp) (libSceFreeType) - console signatures and errors are unverified; the LP64 guest adapter follows the bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftobjs.c). Composite components loaded with `FT_LOAD_NO_RECURSE` are queried through the native slot without exposing its private `subglyphs` pointer; the returned matrix uses signed 64-bit guest fields. Output pointers follow the native API's preconditions.

## change [FT_Bitmap_Init, FT_Bitmap_New, FT_Bitmap_Copy, FT_Bitmap_Convert, FT_Bitmap_Done]

- [FT_Bitmap_Init, FT_Bitmap_New, FT_Bitmap_Copy, FT_Bitmap_Convert, FT_Bitmap_Done](../../../core/libs/prx/libSceFreeType/src/Bitmap.cpp) (libSceFreeType) - console behaviour and error codes are unmeasured; these follow bundled FreeType 2.15.0. Copy and Convert throw when source and target share a non-null buffer; Convert also throws when they are the same object. Other overlapping storage remains forbidden by the native API contract

## change [FT_Request_Size]

- [FT_Request_Size](../../../core/libs/prx/libSceFreeType/src/SizeRequest.cpp) (libSceFreeType) - console signature, request layout and errors are unverified; the guest request follows the LP64 public headers of the bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/include/freetype/freetype.h). Host overflow behavior remains that of the bundled build. On Windows, native `FT_Long` is 32 bits; valid requests whose width or height exceeds that range throw before changing the size.

## change [FT_Select_Size]

- [FT_Select_Size](../../../core/libs/prx/libSceFreeType/Export.cpp) (libSceFreeType) - console signatures and errors are unverified; the LP64 guest adapter follows the bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftobjs.c). Bitmap-strike selection and size metrics are checked against native FreeType with generated BDF fonts; other font drivers have not been exercised through this entry point.

## change [FT_Get_Charmap_Index, FT_Get_CMap_Language_ID, FT_Get_CMap_Format]

- [FT_Get_Charmap_Index, FT_Get_CMap_Language_ID, FT_Get_CMap_Format](../../../core/libs/prx/libSceFreeType/src/Charmap.cpp) (libSceFreeType) - console signatures and return values are unverified; the adapter follows bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftobjs.c) and the existing guest LP64 model. Charmaps must be the face's original read-only guest records; copied or otherwise unregistered records with a non-null face throw instead of reading private native cmap fields from guest memory

## change [FT_Get_PS_Font_Private]

- [FT_Get_PS_Font_Private](../../../core/libs/prx/libSceFreeType/src/PostScriptPrivate.cpp) (libSceFreeType) - console ABI, backend version and errors are unverified; this follows bundled FreeType 2.15.0. The guest private dictionary uses LP64 fixed-point and long fields; values and unused array elements are copied from the native font driver without reinterpretation. Returning `FT_Err_Invalid_Argument` for an inaccessible output range is a host-safety fallback, not measured console behaviour.

## change [FT_Get_X11_Font_Format, FT_Get_FSType_Flags]

- [FT_Get_X11_Font_Format, FT_Get_FSType_Flags](../../../core/libs/prx/libSceFreeType/src/FaceInfo.cpp) (libSceFreeType) - console signatures, format labels and embedding-flag behavior are unverified; the adapter follows bundled FreeType 2.15.0's [format](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftfntfmt.c) and [FSType](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftfstype.c) services. Format strings borrow native driver storage; the console's string lifetime has not been measured

## change [FT_Get_Kerning]

- [FT_Get_Kerning](../../../core/libs/prx/libSceFreeType/Export.cpp) (libSceFreeType) - the name and NID `LPtlB241JSg` occur in the [PS5 3.20 libSceFreeTypeOt inventory](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceFreeTypeOt.c), but the console signature and kerning results are unverified. The adapter assumes the existing LP64 guest layout and follows bundled FreeType 2.15.0 for scaling, rounding and errors

## change [FT_Set_Char_Size]

- [FT_Set_Char_Size](../../../core/libs/prx/libSceFreeType/Export.cpp) (libSceFreeType) - console ABI, FreeType version and error compatibility are unverified. The name and NID `xuY99Qcb108` are in the [PS5 3.20 inventory](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceFreeTypeOt.c); the LP64 signature and behavior follow bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftobjs.c), not a console measurement. After applying its defaults and minimum-size clamp, requests whose `dimension * dpi + 36` exceeds the host's signed `FT_Long` range throw before the native call. This is a 32-bit limit on Windows; larger console requests remain unsupported.

## change [FT_Get_Gasp]

- [FT_Get_Gasp](../../../core/libs/prx/libSceFreeType/Export.cpp) (libSceFreeType) - console FreeType version and query-result compatibility are unverified. The guest face adapter follows bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftgasp.c) and its existing LP64 face bridge.

## change [FT_Get_CID_Registry_Ordering_Supplement, FT_Get_CID_Is_Internally_CID_Keyed and FT_Get_CID_From_Glyph_Index]

- [FT_Get_CID_Registry_Ordering_Supplement, FT_Get_CID_Is_Internally_CID_Keyed and FT_Get_CID_From_Glyph_Index](../../../core/libs/prx/libSceFreeType/Export.cpp) (libSceFreeType) - console ABI/version and CID metadata equivalence are unverified. The adapters follow bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftcid.c) through the existing face bridge; returned registry/ordering strings have the native face's lifetime.
