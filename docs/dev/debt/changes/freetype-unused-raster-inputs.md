# libSceFreeType

## change [FT_Outline_Render]

- [FT_Outline_Render](../../../core/libs/prx/libSceFreeType/src/OutlineRender.cpp) (libSceFreeType) - console signature, `FT_Raster_Params` layout and errors are unverified; the adapter follows bundled [FreeType 2.13.3](https://github.com/freetype/freetype/blob/42608f77f20749dd6ddc9e0536788eaad70ea4b5/src/base/ftoutln.c) with an LP64 parameter block (96 bytes, clip box at 64). The outline is rendered from a native copy, a bitmap target is written in place, and `gray_spans` is called with the native spans through a trampoline using the guest's calling convention. `black_spans`, `bit_test` and `bit_set` are ignored and left unchanged: [ftimage.h](https://github.com/freetype/freetype/blob/42608f77f20749dd6ddc9e0536788eaad70ea4b5/include/freetype/ftimage.h) marks them unused and no FreeType 2.13.3 or 2.15.0 renderer reads them. A guest coordinate outside the host `FT_Pos` range throws on Windows, where the native type is 32 bits

## change [FT_Library_SetLcdFilterWeights]

- [FT_Library_SetLcdFilterWeights](../../../core/libs/prx/libSceFreeType/src/LcdFilter.cpp) (libSceFreeType) - as for `FT_Library_SetLcdFilter`, the bundled build returns `FT_Err_Unimplemented_Feature` for every library handle and weights pointer without reading either, and no weights take effect; the signature is unverified. With a system FreeType built with `FT_CONFIG_OPTION_SUBPIXEL_RENDERING` (`ANYPS5_USE_SYSTEM_DEPS`), the five weights are copied from the guest buffer before the call, and an unreadable or misaligned library handle or unreadable weights throw through `NotImplemented_nid_no_patch`

## change [FT_Library_SetLcdFilter]

- [FT_Library_SetLcdFilter](../../../core/libs/prx/libSceFreeType/src/LcdFilter.cpp) (libSceFreeType) - the bundled FreeType 2.15.0 is built without `FT_CONFIG_OPTION_SUBPIXEL_RENDERING`, so the call returns `FT_Err_Unimplemented_Feature` for every library handle and filter without reading the handle, as in [ftlcdfil.c](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftlcdfil.c), and no filter takes effect. Firmware 13.42's `libSceFreeTypeOt.sprx` returns 7 under the same NID without reading an argument ([libSceFreeTypeOt](libSceFreeTypeOt.md)); whether the console's libSceFreeType enables subpixel rendering and its signature are unverified. With a system FreeType built with that option (`ANYPS5_USE_SYSTEM_DEPS`), an unreadable or misaligned library handle throws through `NotImplemented_nid_no_patch`
