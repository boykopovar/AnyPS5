# shader

## change [`image_get_resinfo` through DIM 1D on a cube, 2D-array or 3D T#]

- [`image_get_resinfo` with a DIM that differs from the T#'s type](../../../core/shader/recompiler/Optimization/src/ResourceMaterializer.cpp) - the PS5's gfx1013 is not measured. For a T# from an image table, or one the program also reads or samples with the same DIM, a pair without a matching view throws and `MIN_LOD` is ignored; GCN shaders keep their own rules. Otherwise it follows [hardware oracle](../HW_ORACLE.md) runs on gfx1010 and gfx1036 (driver 32.0.21045.29003), identical for all 64 pairs: DIM 1D, 2D and 2D_MSAA report 0 layers, the others `DEPTH - BASE_ARRAY + 1` for an array or cube T# (6 for a cube where the two are equal) and 1 for the rest. 1D and 1D-array T#s put them in the height, others in the third component, which for a 3D T# is always the depth. A mip below the integer part of `MIN_LOD`, counted from level 0, reports zero sizes.
