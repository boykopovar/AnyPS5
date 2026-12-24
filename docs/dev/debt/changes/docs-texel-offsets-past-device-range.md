# shader

## add Functional

- [Texel offsets past the device range](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) (shader recompiler) - the part of an `image_sample*_o` offset outside `minTexelOffset`/`maxTexelOffset` (a gather's outside the gather limits) is added to the coordinate as texels over the level's size. Exact results were measured only with point filtering on 16x16 textures and integral LODs. Not exact or not measured: between two mip levels the other level moves by the wrong texel count, a gradient level ignores anisotropy, an explicit level ignores the S# LOD clamps, an instruction bias drops the S# LOD range from the level, sizes that are not powers of two can round to the next texel, and a computed offset on an implicit-LOD sample uses shader-derivative gradients, which skip the `maxSamplerLodBias` clamp of an instruction bias. Native offsets were compared on gfx1036 (AMD Windows driver), not the PS5's gfx1013.
