# libcairo

## change implements eight font-option lifecycle

- [FontOptions.cpp](../../../core/libs/prx/libcairo/FontOptions.cpp) implements eight font-option lifecycle, antialias and hint-setting helpers with Cairo-compatible owned state and a protected nil object. Non-null, non-nil font-options pointers that these exports and `cairo_set_font_options`, `cairo_scaled_font_create` and `cairo_scaled_font_get_font_options` cannot read or write call `GuestFault_nid_no_patch`, because Cairo 1.18.0 dereferences them. Null and the failed-allocation nil object keep their existing answers. Console behaviour is unmeasured. Tested on Windows and Linux sanitizers.
