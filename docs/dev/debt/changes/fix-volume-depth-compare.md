# shader

## add Functional

- [3D depth comparisons](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) (`image_sample_c`, `_c_lz` and `_c_lz_o` through a 3D T#) are measured with a [hardware oracle](../HW_ORACLE.md) on gfx1010 and gfx1036, not the PS5's gfx1013. These throw: a LOD other than 0 unless the view has one level, derivatives, comparison gathers, different min and mag filters, anisotropic filters, min/max reduction, border color tables, unnormalized coordinates, image or sampler tables, and disagreeing samplers. Color formats other than 16_UNORM and 32_FLOAT return 0 as in 2D; of these only 8_8_8_8_UNORM was measured in 3D. Vulkan has no such comparison, so the shader compares eight fetched texels and filters the results with 1/256 weights, coordinate ties to even; offsets apply before the half-border clamp, and those modes act as clamp to edge and mirror once to edge on a point-filtered axis. 16_UNORM clamps the reference to [0,1].
