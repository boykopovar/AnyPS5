# libSceAgcDriver

## add Functional

- [Sampled depth HTILE proved from a pipe-aligned Z descriptor](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver): that the texture unit applies the HTILE at the metadata address of a single-sample, single-level 2D R32 float or R16 unorm texture with a pipe-aligned SW_64KB_Z_X descriptor, fill or not, is inferred from PPSA38500's save loading, not measured; a colour texture with that swizzle and pipe-aligned DCC matches too. The span read is the size of a non-pipe-aligned HTILE. Copied words read stored until a fill containing the copy is noted after it and its dispatch is recorded; only the newest 256 copy ranges are kept. Pending GPU writes over the span are waited for or read stored. The scan on each lookup is not measured.
