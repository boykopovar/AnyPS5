# libSceFreeType

## change [FT_Get_Var_Design_Coordinates]

- [FT_Get_Var_Design_Coordinates](../../../core/libs/prx/libSceFreeType/src/Variations.cpp) (libSceFreeType) - console signature is unverified; the adapter forwards to bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftmm.c). The LP64 variation structures are the native ones, so a host with a 32-bit `FT_Long` (Windows) throws where a structure is returned; coordinates are converted element by element and a value outside the host `FT_Fixed` range throws there

## change [FT_GlyphSlot_Embolden]

- [FT_GlyphSlot_Embolden](../../../core/libs/prx/libSceFreeType/Export.cpp) (libSceFreeType) - console signature is unverified; the adapter follows bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftsynth.c) for outline and bitmap slots, copying in the guest slot's outline point changes before the call and republishing the slot after it. A guest outline coordinate outside the host `FT_Pos` range throws on Windows, where the native type is 32 bits

## change [FT_Open_Face]

- [FT_Open_Face](../../../core/libs/prx/libSceFreeType/Export.cpp) (libSceFreeType) - console signature, `FT_Open_Args` layout and errors are unverified. The adapter follows bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftobjs.c) with the LP64 argument layout. `FT_OPEN_MEMORY`, `FT_OPEN_PATHNAME` and `FT_OPEN_STREAM` sources are supported. A path is read into memory owned by the face, as in `FT_New_Face`. The stream bridge adapts the guest layout to the host's `FT_ULong` width and lives until face destruction. Source sizes and positions above the host `FT_ULong` range, mixed source flags and `FT_OPEN_DRIVER` throw. Guest stream close callbacks run on face destruction and on FreeType open errors. Caller-owned streams and font bytes must remain valid until the face is freed.
  - `FT_OPEN_PARAMS` supports `FT_PARAM_TAG_IGNORE_TYPOGRAPHIC_FAMILY` and `FT_PARAM_TAG_IGNORE_TYPOGRAPHIC_SUBFAMILY` as used by the bundled [SFNT loader](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/sfnt/sfobjs.c). Other tags throw. A negative count or an unreadable parameter array returns `FT_Err_Invalid_Argument` before opening the source. These errors and the parameter behavior on a console are unverified.

## change [FT_Reference_Face]

- [FT_Reference_Face](../../../core/libs/prx/libSceFreeType/Export.cpp) (libSceFreeType) - console signature, reference-counter limits and finalizer behavior are unverified; the LP64 guest adapter follows bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftobjs.c). Counter overflow and reentrant finalization have not been measured on the console.

## change OpenOrbis samples read

- [FT_Init_FreeType, FT_New_Face, FT_Set_Pixel_Sizes, FT_Get_Char_Index, FT_Load_Glyph, FT_Render_Glyph](../../../core/libs/prx/libSceFreeType/Export.cpp) (libSceFreeType) - the PS4 library is taken to be FreeType 2 built for LP64: the face, size, charmap, glyph slot, bitmap and outline layouts follow the public headers of the bundled FreeType 2.15.0 with a 64-bit `long`, which matches the offsets the OpenOrbis samples read (`face->glyph` at 0x98, `slot->advance` at 0x80, `slot->bitmap` at 0x98, `slot->bitmap_left` at 0xc0). Which FreeType version and options the console library is built with is unknown, so the behaviour and error codes are those of FreeType 2.15.0. The OpenOrbis font, keyboard, threading, system and SDL2 samples import these six functions

## change has no console ABI or behaviour verification

- [FT_Outline_Get_BBox](../../../core/libs/prx/libSceFreeType/src/CurveBounds.cpp) has no console ABI or behaviour verification; extrema and errors follow [FreeType 2.13.3](https://github.com/freetype/freetype/blob/42608f77f20749dd6ddc9e0536788eaad70ea4b5/src/base/ftbbox.c) with LP64 arithmetic, not bundled FreeType 2.15.0, whose [`cubic_peak`](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftbbox.c#L276-L364) scales by the width of `FT_Pos`; the contour walk is `FT_Outline_Decompose` and throws where it does. Missing nonempty arrays, signed overflow in the extremum arithmetic, cubic control distances whose low 32 bits are zero and a negative cubic peak that must be shifted left throw; the bundled source is undefined there.
