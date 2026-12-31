# shader

## add Functional

- [S# Z_FILTER](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) (word 2 bits 24-25) is applied in the shader where the host sampler cannot, to float DIM 3D samples that read one known level: a single-level T#, an S# whose mip filter or maximum LOD holds the LOD at 0, or a level-zero sample. Not covered, so the slices still follow the XY filter: samples of a mipmapped 3D T# at a varying LOD, S#s from a table, and integer or converted formats. The rule (1 nearest slice, 2 the two nearest slices, 0 and 3 the XY filter; 3D depth comparisons throw on 3; TRUNC_COORD truncates instead of rounding to 1/256 texel; and the shader's own LOD bias saturating to -16..16-1/256 before the S# bias is added in full) is measured on RDNA1 (gfx1010) and RDNA2 (gfx1036), not on the PS5's gfx1013. Closes when: the level of a mipmapped sample is computed in the shader.
