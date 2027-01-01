# libSceFreeTypeOt

## add Functional

- [FT_New_GlyphSlot, ft_glyphslot_free_bitmap, ft_glyphslot_set_bitmap and ft_glyphslot_alloc_bitmap guest pointers](../../../core/libs/prx/libSceFreeTypeOt/src/GlyphSlot.cpp) (libSceFreeTypeOt) - Callbacks require stable live records and must not throw after consuming a block. As in [FreeType 2.4.11](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/ftobjs.c#L264-L312), the memory callback sees the old owned buffer until [free returns](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/include/freetype/internal/ftmemory.h#L147-L151). Guest copies preserve errno. Slot creation rolls back partial allocations. Host fallbacks for failed write preflight or same-thread bitmap release reentry on the same slot leave ownership intact and reject allocation with `Invalid_Argument`. Console behavior is unmeasured.
