# libfreetype

## change [FT_Set_MM_WeightVector, FT_Set_Named_Instance]

- [FT_Set_MM_WeightVector, FT_Set_Named_Instance](../../../core/libs/prx/libfreetype/src/MultipleMasters.cpp) (libfreetype) - the console's FreeType version is unverified. Both setters follow [FreeType 2.15.0](https://github.com/freetype/freetype/blob/37515cf56ba3349656049edbed89ffc6f6466f2d/src/base/ftmm.c) on faces opened through libSceFreeType. The guest receives the face index, style name, face metrics and active size. Weights use the console's 64-bit `FT_Fixed`. Windows rejects weights outside the host's 32-bit range with `Invalid_Argument`. The adapter reads at most the design count reported by `FT_Get_MM_WeightVector`, as FreeType's Type 1 driver does.
