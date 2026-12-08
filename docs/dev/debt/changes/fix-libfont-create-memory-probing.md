# libSceFont

## add Unknown function info

- [sceFontMemoryTerm and sceFontCreateRendererWithEdition guest bounds](../../../core/libs/prx/libSceFont/src/Library.cpp): `sceFontMemoryTerm` reads `record.iface` through `Font::CopyInGuest` when `attr_bits` enables mspace destruction and returns `SCE_FONT_ERROR_INVALID_MEMORY` without clearing `memory` when unreadable; `sceFontCreateRendererWithEdition` rejects `RendererSelection::size` smaller than `sizeof(RendererNative)` with `SCE_FONT_ERROR_INVALID_PARAMETER` instead of underallocating. Console behaviour for both error paths is unmeasured; this is a host-safety fallback.
