# shader

## add Functional

- [Cube samples](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) blend across face edges as RDNA2 does only through a directly bound cube T# that the program reads with nothing but DIM CUBE `image_sample` and `image_gather4` forms without depth comparison, gradients, an LOD clamp, or a gather LOD or bias. Every other cube access, and every cube on a device without `imageCubeArray` or `VK_EXT_non_seamless_cube_map`, goes through a 2D-array view, where a bilinear sample near a face edge clamps to that face's edge texels: image tables, depth comparison, gradients, DIM 2D accesses, and a T# that the program also loads or queries. The reference is gfx1036 (AMD Windows driver 32.0.21045.16010, [hardware oracle](../HW_ORACLE.md)), with `DISABLE_CUBE_WRAP` clear; the PS5's gfx1013 is not measured.
