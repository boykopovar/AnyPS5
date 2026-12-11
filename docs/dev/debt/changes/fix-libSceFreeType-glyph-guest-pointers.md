# libSceFreeType

## add Unknown function info

- [FT_Get_Glyph, FT_Glyph_Copy, FT_Glyph_Get_CBox, FreeTypeNewGlyph, FreeTypeGlyphMutationToBitmapHost, FreeTypeGlyphMutationTransformHost, FreeTypeGlyphMutationStrokeHost, FreeTypeGlyphMutationStrokeBorderHost](../../../core/libs/prx/libSceFreeType/src/Glyph.cpp) (libSceFreeType) - console fault behavior for invalid guest pointers is not measured; unreadable or unwritable guest slot, library, outline, glyph, target, bbox, origin, matrix, and delta pointers are validated through `GuestCopyIn`/`GuestCopyOut` and `GuestArena::HostWrite` while preserving `errno`, returning FreeType error codes (or returning early for `FT_Glyph_Get_CBox`). Libraries are checked via `IsRegisteredLibrary_nid_no_patch` before reading or scanning `library->faces`, and bitmap slots match `slot->internal` against `library->faces` without dereferencing it directly.
