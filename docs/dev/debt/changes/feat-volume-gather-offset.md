# shader

## change [3D gathers]

- [3D gathers](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) (`image_gather4_lz` and `_lz_o` through a 3D T#) follow [hardware oracle](../HW_ORACLE.md) measurements on gfx1036 and gfx1010, not the PS5's gfx1013. Border color tables, swizzled or integer textures with border addressing, image or sampler tables, unnormalized coordinates and disagreeing samplers throw. Each coordinate is wrapped to [0,1), mirrored to [0,2) or clamped to [-64,64] (NaN reads as 0), multiplied by the extent and 256 and rounded half up exactly; x and y then move back half a texel, z does not. The signed 6-bit texel offsets are added to the texel indices before addressing. Half-border modes pin the lower texel of a pair to [-1, extent-1]; a pinned pair is in ascending order even where mirror once reversed it. On z they act as clamp to edge and mirror once to edge. LOD clamp, bias, filters and anisotropy are ignored; the view's base level is read.
