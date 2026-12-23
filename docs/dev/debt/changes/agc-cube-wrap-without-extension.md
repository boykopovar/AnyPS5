# libSceAgcDriver

## change [Cube texture descriptors]

- [Cube texture descriptors](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestTextureResource.cpp) of two to five slices load, store and update as RDNA1 and RDNA2 do: face f is slice `BASE_ARRAY`+f up to `DEPTH`; past it a load and an atomic return 0 and a store and an atomic write nothing (gfx1010 and gfx1036, `tools/hw-oracle`, every level, 32_UINT). A dimension query reports `DEPTH`-`BASE_ARRAY`+1 slices (gfx1036, #11507). BY2 and BY4 accesses, and loads, stores, atomics and dimension queries through an image table, still throw (a table record does not carry the slice count), as do stores, atomics and mip loads of GCN guest shaders, which are not measured. Out-of-range cube-array sampling is unimplemented; PS5 equivalence is unmeasured. A range of fewer than six slices samples six faces from `BASE_ARRAY` (measured with `tools/hw-oracle` on gfx1036 for two to five slices, and on RX 6600, gfx1032, for equal `BASE_ARRAY` and `DEPTH`); one of six or more keeps every slice up to `DEPTH`.

## remove [Table S#]
