# libSceFreeType

## add Functional

- [Read-only bitmaps in FT_Bitmap_Embolden](../../../core/libs/prx/libSceFreeType/src/Bitmap.cpp) (libSceFreeType) - a bitmap that bundled [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftbitmap.c) emboldens is checked for writing before the native call, so a read-only one faults where FreeType would return an allocation error without writing it. Faulting on the library and bitmap records FreeType dereferences is not measured on a console.
