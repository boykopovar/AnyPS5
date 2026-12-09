# libcairo

## add Functional glyphs

- [Scaled font handles](../../../core/libs/prx/libcairo/FontPipeline.cpp) - a null scaled font in `cairo_scaled_font_get_font_face`, `cairo_scaled_font_glyph_extents`, `cairo_scaled_font_text_to_glyphs` and, with valid options, `cairo_scaled_font_get_font_options` calls `GuestFault_nid_no_patch`: Cairo 1.18.0 reads the font's status before any other check, after `cairo_scaled_font_glyph_extents` zeroes its extents. Console behaviour is unmeasured.
