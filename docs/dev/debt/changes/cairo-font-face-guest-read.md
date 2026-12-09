# libcairo

## change [FreeType font faces]

- [FreeType font faces](../../../core/libs/prx/libcairo/FontFace.cpp) follow Cairo 1.18.0 for lifetime only: `cairo_ft_font_face_create_for_ft_face` returns the cached face for the same guest `FT_Face`, `face_index` and load flags with one more reference, the face does not reference the `FT_Face`, and user data is released in reverse order after the face leaves the cache. Cairo's "zombie" face is not modelled because scaled fonts throw. A null or unreadable `FT_Face`, whose `face_index` Cairo reads first, and a null font face in `cairo_font_face_get_user_data` or `cairo_font_face_set_user_data` call `GuestFault_nid_no_patch`. Setting user data on a font face from its own finalizer, or destroying it there without its own reference, throws because Cairo then modifies or frees what it is finalizing. The PS5 prototypes and console behaviour are unverified.
