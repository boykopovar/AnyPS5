# libSceFreeTypeOl

## remove Raster5 add/export/remove/support

## remove Smooth LCD and LCD vertical add/export/remove/support

## add Exported module class records

- [Legacy renderer modules](../../../core/libs/prx/libSceFreeTypeOl/LegacyRenderers.cpp) (libSceFreeTypeOl) - Raster5, Smooth LCD and Smooth LCD-V are adapted from FreeType 2.4.12 and registered as `raster5`, `smooth-lcd` and `smooth-lcdv`; their add/export/remove/support exports install and expose the native classes. Guest record method slots point to `GuestModuleMethod_nid_no_patch`, so a guest adds the record and FreeType calls the native renderer; direct guest calls to those slots throw. A 16 KiB host pool per module replaces the library raster pool removed in 2.15. Bitmaps match a 2.4.12 reference on the test outlines; console execution, other glyphs, clipping, unprefixed handles, the subpixel branch (compiled out in both builds) and large LP64 coordinates are unverified. Closes when: compared with a console module.

## add System dependencies

- [Legacy renderer system-dependency stubs](../../../core/libs/prx/libSceFreeTypeOl/ModuleWrappers.cpp) (libSceFreeTypeOl) - the count in the paragraph above predates the legacy renderers: with `ANYPS5_USE_SYSTEM_DEPS=ON` the 12 Raster5, Smooth LCD and Smooth LCD-V NIDs now compile as explicit throwing stubs, so 87 module-wrapper NIDs are stubs and 5 exports remain unchanged. The bundled build implements the renderers in `LegacyRenderers.cpp`.
