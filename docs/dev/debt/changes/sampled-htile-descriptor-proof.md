# libSceAgcDriver

## add Functional

- [Sampled depth HTILE proved from a pipe-aligned Z descriptor](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver): that the texture unit applies the HTILE at the metadata address of a single-sample, single-level 2D R32 float or R16 unorm texture with a pipe-aligned SW_64KB_Z_X descriptor, fill or not, is inferred from PPSA38500's save loading, not measured. A colour texture with that swizzle and pipe-aligned DCC matches too: keys proving no HTILE clear go to the DCC key path, keys that look like one are read as one. The span read is the size of a non-pipe-aligned HTILE. It reads stored under a fill whose dispatch is not recorded and under a copy no later recorded fill contains; copies past the newest 256 are merged, not forgotten. Only the active recorder's pending writes and the last published write snapshot are checked, not another device's. The scan on each lookup is not measured.
