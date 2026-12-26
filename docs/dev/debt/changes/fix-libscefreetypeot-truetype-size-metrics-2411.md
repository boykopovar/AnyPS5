# libSceFreeTypeOt

## add Functional

- [FT_Set_Char_Size, FT_Set_Pixel_Sizes and FT_Request_Size](../../../core/libs/prx/libSceFreeTypeOt/src/TrueTypeSize.cpp) (libSceFreeTypeOt, NIDs `xuY99Qcb108`, `lJxMIwj81SQ`, `PaDk9bdmdhU`) - console prototypes and results are unverified. They call the libSceFreeType wrappers, then follow 2.4.11 [ttdriver.c](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/truetype/ttdriver.c#L218-L255) and [ttobjs.c](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/truetype/ttobjs.c#L1145-L1213): when a scalable TrueType face sets bit 3 of its `head` flags and the request matches no strike, the size metrics take their scales from the integer ppem and round ascender, descender, height and max advance to the nearest pixel. Hinted glyph loading keeps the bundled 2.15.0 hinted metrics. Type 42 and CFF faces, failed requests and null arguments behave as before.
