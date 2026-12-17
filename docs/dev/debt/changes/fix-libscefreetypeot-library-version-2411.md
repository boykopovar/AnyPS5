# libSceFreeTypeOt

## change [FT_Glyph_Copy, FT_Has_PS_Glyph_Names, FT_Library_Version

- [FT_Glyph_Copy, FT_Has_PS_Glyph_Names, FT_Outline_Done, FT_Outline_New, FT_Outline_Render, FT_Property_Get, FT_Property_Set, FT_QAlloc, FT_QRealloc, FT_Realloc and FT_Remove_Module](../../../core/libs/prx/libSceFreeTypeOt/ForwardExports.cpp) (`Dr3F3qrSQ2c`, `x8y0qzLiYOU`, `BqGJsJcFYaM`, `QH2emcgeFck`, `9km02mPqPJE`, `8fAMdZCnewA`, `LsB538+IPrE`, `hz-J3hohXW8`, `KVbmKCGGowg`, `HVSaZbxYi2s`, `5ipBcLYVc2k`) resolve to the libSceFreeType wrappers like the module's other forwarded exports, so the provider's prototypes are assumed to be FreeType's public ones, unverified for its version. Results, limits and throws are those of [the libSceFreeType wrappers](libSceFreeType.md) over the bundled FreeType 2.15.0, not of the provider's 2.4.11-2.4.12 code, and are not compared with a console.

## add Functional

- [FT_Library_Version](../../../core/libs/prx/libSceFreeTypeOt/Export.cpp) (libSceFreeTypeOt, NID `5qqbXOGlHw4`) - the console prototype is unverified. It reports 2.4.11, the version a device (firmware 13.00) returned in [#15865](https://github.com/boykopovar/AnyPS5/pull/15865), for a library with a native handle, and 0.0.0 for a null library as 2.4.11 [ftobjs.c](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/ftobjs.c#L4582-L4608) does; the null case was not measured. The library handle and outputs are checked as in [the libSceFreeType wrapper](libSceFreeType.md): an unreadable or misaligned handle or an unwritable output throws before anything is written. The module's other calls still run bundled FreeType 2.15.0.
