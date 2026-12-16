# libSceFreeTypeOl

## add Signature and layout provenance

- [FT_ClassicKern_Validate and FT_ClassicKern_Free](../../../core/libs/prx/libSceFreeTypeOl/Export.cpp) (libSceFreeTypeOl) - the [PS5 3.20 export inventory](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceFreeTypeOl.c#L2520-L2521) lists both names and NIDs, `pO0sA7m+UKY` and `exDiYq9Q1GM`. The bridge uses the bundled `ftgxval.h` prototypes and the shared `libSceFreeType` face adapter. The provider version and console behavior remain unverified.

## add System dependencies

- [Classic kern validation and release](../../../core/libs/prx/libSceFreeTypeOl/Export.cpp) reuse `libSceFreeType`'s validator and face allocator. Bundled builds register `gxvalid` on first validation when needed. System builds keep both exports and return `Unimplemented_Feature` from validation when the system FreeType library lacks that service.
