# libSceFreeType

## add Functional

- [ft_stub_set_char_sizes and ft_stub_set_pixel_sizes](../../../core/libs/prx/libSceFreeType/src/SizeRequest.cpp) (libSceFreeTypeOt, libSceFreeTypeOl) - follow [FreeType 2.4.12](https://github.com/freetype/freetype/blob/cecf93ef90c660a8b0b45e5adbbfb5ea443fb6b9/src/base/ftobjs.c) and pass the request to the driver of the bundled FreeType; not measured on a console. With `ANYPS5_USE_SYSTEM_DEPS` both throw.
