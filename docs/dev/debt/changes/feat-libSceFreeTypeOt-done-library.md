# libSceFreeTypeOt

## add Functional

- [FT_Done_Library](../../../core/libs/prx/libSceFreeTypeOt/src/Library.cpp) (libSceFreeTypeOt) - NID `1XCz6Gk0Lt4`, which the console exports from both `libSceFreeTypeOt` and `libfreetype` in the 3.20 catalogues. The behaviour follows bundled FreeType 2.15.0, [ftobjs.c:5571](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftobjs.c). No console run measured it. It drops the guest reference count and destroys the library at zero, in the same order as FT_Done_FreeType. Its partner FT_Reference_Library already ships. The library created by FT_New_Library keeps its guest FT_Memory record until the last release.
