# shader

## add Functional

- [3D depth comparisons through a 1D T#](../../../core/shader/recompiler/Optimization/src/ResourceMaterializer.cpp) (`image_sample_c` and its `_lz`, `_l`, `_b`, `_d`, `_cl` and offset forms) take the DIM 1D comparison path. Measured with a [hardware oracle](../HW_ORACLE.md) on gfx1010 and gfx1036, not the PS5's gfx1013: on a 64-texel 32_FLOAT 1D T# with several levels each form equals its DIM 1D form bit for bit, whatever v, r, their gradients and the y and z offsets hold, with wrap and clamp to edge under point and trilinear filters and a white border under point filters, in wave32 and wave64. Not measured there: other clamp modes, a filtered border, 16_UNORM, 1D array T#s and `_cl_o`. Comparison gathers, color formats and 1D array T#s throw. Pixel and compute shaders take the implicit LOD from the quad's derivatives of u; compute shaders without complete derivative quads, and all other stages, use LOD 0.
