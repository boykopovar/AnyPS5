# libSceFreeTypeOt

## add Functional

- [FT_New_GlyphSlot, ft_glyphslot_free_bitmap, ft_glyphslot_set_bitmap and ft_glyphslot_alloc_bitmap guest pointers](../../../core/libs/prx/libSceFreeTypeOt/src/GlyphSlot.cpp) (libSceFreeTypeOt) - raw slots require live caller-provided FreeType records and stable mappings during callbacks. As in [FreeType 2.4.11](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/ftobjs.c#L264-L312), the memory callback sees the old owned buffer until [free returns](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/include/freetype/internal/ftmemory.h#L147-L151). Guarded writes preflight the destination before release. Guest copies preserve errno. Slot creation rolls back partial allocations. Inaccessible slot fields return `Invalid_Argument` or leave the slot unchanged as host fallbacks. Console behavior is unmeasured.
