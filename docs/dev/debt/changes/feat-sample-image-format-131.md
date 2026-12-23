# shader

## change [Converted unorm images]

- [Converted unorm images](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) (formats 30, 37 and 44, viewed as R32_UINT) throw for horizontal gathers, LOD queries, border and mirrored addressing, unequal or other filters, min/max reduction, unnormalized coordinates, image or sampler tables, 16-bit data, a DST_SEL of a missing W, and several mip levels unless the access is `_lz`. Samples and gathers fetch, decode and blend texels in the shader, with bilinear weights rounded to 1/256 (gfx1035, #5958). `image_gather4` rounds the coordinate minus one half to 1/256 of a texel, halves up, before the floor: on gfx1010 and gfx1036 ([hardware oracle](../HW_ORACLE.md)) `_lz` and `_lz_o` matched on 1024 of 1024 rows per case. gfx1013 is not measured. A shader gets these modes once a converted T# reaches it (`ConvertedSampleRequired`), so it is prepared twice per run.
