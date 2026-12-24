# shader

## add Functional

- [Texel offsets past the device range](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) (shader recompiler) - the part of an `image_sample*_o` offset outside `minTexelOffset`/`maxTexelOffset` (a gather's outside the gather limits) is added to the coordinate as texels over the level's size. Exact results were measured only with point filtering on 16x16 textures and integral LODs. Not exact or not measured: between two mip levels the other level moves by the wrong texel count, a gradient level ignores anisotropy, a sampler read from a table adds neither its S# bias nor its S# LOD clamps to the level, sizes that are not powers of two can round to the next texel, and with narrow limits and maintenance8 every implicit-LOD sample with a computed offset, even in range, adds a LOD query, a size query and shader-derivative gradients. Native offsets were compared on gfx1036 (AMD Windows driver), not the PS5's gfx1013.
