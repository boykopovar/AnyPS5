# shader

## change [3D image accesses bound to a 1D T#]

- [3D image accesses bound to a 1D T#](../../../core/shader/recompiler/Optimization/src/ResourceMaterializer.cpp) throw for stores, gathers, queries (comparisons: own entry) and samples with an LOD clamp, `_cd`, A16 or G16. The rest follow [hardware oracle](../HW_ORACLE.md) measurements on gfx1010, unverified on gfx1013. `image_load[_mip]` reads x at z = 0 for any y and returns zero for other z, x past the level and mips past the last. Samples ignore v and r: the plain, `_lz` and `_l` forms matched DIM 1D with point filters, and `_o`, `_lz_o`, `_l_o`, `_b`, `_b_o`, `_d` and `_d_o` also ignore the v and r gradients and the y and z offsets, bit for bit on gfx1010 and gfx1036, with point and trilinear filters, wrap, clamp and border, wave32 and wave64. Outside pixel shaders the implicit LOD, also under a bias, is 0, where the hardware uses the quad's derivatives.
