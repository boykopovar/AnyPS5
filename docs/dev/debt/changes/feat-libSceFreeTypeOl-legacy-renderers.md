# libSceFreeTypeOl

## remove Raster5 add/export/remove/support

## remove Smooth LCD and LCD vertical add/export/remove/support

## add Exported module class records

- [Legacy renderer modules](../../../core/libs/prx/libSceFreeTypeOl/LegacyRenderers.cpp) (libSceFreeTypeOl) - Raster5, Smooth LCD and Smooth LCD-V are adapted from FreeType 2.4.12 and registered as `raster5`, `smooth-lcd` and `smooth-lcdv`; their add/export/remove/support exports install and expose the native classes. `FT_RASTER_OPTION_ANTI_ALIASING` is enabled for Raster5; the console's option is unmeasured, but stock 2.4.12 Raster5 rejects every gray render, so a usable console module implies AA. Guest record method slots point to `GuestModuleMethod_nid_no_patch`; the title path uses the native renderer. Closes when: compared with a console module.
- [Legacy renderer raster safety](../../../core/libs/prx/libSceFreeTypeOl/LegacyRaster5.c) (libSceFreeTypeOl) - The Raster5 gray sweep is clamped to the bitmap, unlike 2.4.12 with anti-aliasing, which writes up to 4 bytes past a width-multiple-of-4 bitmap; 29 Raster5 bitmaps differ. Gray widths or heights of 16384 and mono widths or heights of 32768 or more return `FT_Err_Raster_Overflow` before rasterising, where 2.4.12 with AA can hang or crash. The 16 KiB pool is allocated lazily from `FT_Memory`; allocation failure returns `FT_Err_Out_Of_Memory` without changing the renderer list. Closes when: console limits and the clamped bitmaps are measured.
- [Legacy LCD outline decomposition](../../../core/libs/prx/libSceFreeTypeOl/LegacySmoothRaster.c) (libSceFreeTypeOl) - The smooth renderers use the FreeType 2.4.12 outline decomposer, not 2.15's; this preserves 2.4.12 acceptance and rejection of cubic tag runs and decreasing contours. The 2.15 decomposer differs on 204 synthetic outlines but no real-font case. Closes when: a console trace covers malformed cubic runs.
- [Legacy LCD renderer selection](../../../core/libs/prx/libSceFreeTypeOl/LegacyRenderers.cpp) (libSceFreeTypeOl) - Adding `smooth-lcd` or `smooth-lcdv` does not change the current renderer. With bundled 2.15 `smooth` first, `FT_Render_Glyph` in LCD mode uses 2.15 output until `FT_Set_Renderer` selects the legacy class; 2.4.12 `smooth` refuses LCD and falls through to `smooth-lcd`. Closes when: the console's default renderer order is measured.
