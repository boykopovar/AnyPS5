# shader

## change [Color comparison sampling]

- [Color comparison sampling](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) (`image_sample_c*` and `image_gather4_c*` of a 2D, 2D-array or cube color T#, in formats 1 to 77 except 7 and 22, 128 to 137 and 169 to 182; not depth-bits views) reads no texel: a channel whose DST_SEL is 1 gives integer 1 (0x0001 in 16-bit results), not 1.0, and every other channel 0; a gather repeats the channel its dmask selects. Measured with the [hardware oracle](../HW_ORACLE.md) on RDNA1 (gfx1010) and RDNA2 (gfx1036) for all clamp modes, filters, anisotropy, reductions, functions, border types 0 to 2, unnormalized coordinates, LOD forms, gradients, offsets and mip counts, not on gfx1013. Still throw: a border color table, sampler and image tables, 1D and multisampled T#s, the unmeasured formats 142 to 145, and formats the driver has no host image for (31 to 33, 35, 38 to 40, 42, 45 to 47, 49, and scaled ones the device cannot sample). 3D T#s are not measured here.

## change [Shared sampling lowering]

- [Shared sampling lowering](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) rounds the array layer of a converted unorm sample half to even, following adriadam10's RDNA2 gfx1035 measurements in [#907](https://github.com/boykopovar/AnyPS5/pull/907#pullrequestreview-5439697732), not measurements on a PS5. The layer selection is tested with distinct values in four layers

## change [Converted unorm images]

- [Converted unorm images](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) (10_11_11_UNORM, read and written through an R32_UINT view) are sampled in the shader: `image_sample` of a 2D or 2D array view fetches one or four texels at LOD 0, decodes and blends them, with equal point or bilinear filters and wrap or clamp-to-edge addressing. A shader gets these modes only once a converted descriptor reaches it (`ConvertedSampleRequired`), so it is prepared twice per run; the record is not kept across runs. Bilinear weights are rounded to 1/256, ties to even, as measured on RDNA2 (gfx1035) by adriadam10 in #5958, which also matched point sampling, decoding, swizzles and addressing. A sample that is not `_lz` needs an image with one mip level; gathers, LOD queries, clamp-to-border and mirrored addressing, other filters, min/max reduction, unnormalized coordinates, images selected at run time, 16-bit data and a DST_SEL of the missing W channel throw.
