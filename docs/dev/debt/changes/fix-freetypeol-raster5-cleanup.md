# libSceFreeTypeOl

## add Functional

- [Legacy Raster5 origin and error cleanup](../../../core/libs/prx/libSceFreeTypeOl/LegacyRenderers.cpp) (libSceFreeTypeOl) - Console `libSceFreeTypeOl` behavior when `raster5` renders with a non-null `origin` or fails inside `raster_render` is unmeasured. `LegacyRaster5Render` copies `origin` before translating (avoiding aliasing into `slot->outline`), restores the outline in `Exit:` across success and error paths via wrapping unsigned negation, and frees `bitmap->buffer` while clearing `FT_GLYPH_OWN_BITMAP` on `raster_render` failure. `slot->bitmap` dimensions and format fields remain overwritten on allocation or `raster_render` failure, as in `LegacySmoothRenderGeneric` and FreeType `ftrend1.c`; pre-existing `FT_GLYPH_OWN_BITMAP` buffers remain until span checks and pool application pass, matching `LegacySmoothRenderGeneric`. Closes when: measured on console.
