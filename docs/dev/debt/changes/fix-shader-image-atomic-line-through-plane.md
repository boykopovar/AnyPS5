# shader

## change [2D stores to 1D storage images]

- [2D stores and atomics through a 1D T#](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp): an `image_store` with DIM 2D through a 1D T# writes texel x and ignores y, measured on RDNA2 (gfx1035) for y from 0 to 4 and 0xffffffff, single- and four-component formats and a 1x1 8_8_8_8_UNORM T#. With DIM 2D_ARRAY it writes texel x, ignoring y, only when the slice is 0, measured on RDNA2 (gfx1036) with the [hardware oracle](../HW_ORACLE.md) on a 64-texel linear 32_UINT T# with DEPTH 0 and 3, for y of 0, 1, 3 and 0xffffffff and slices 0, 1, 2, 5 and 0xffffffff. The PS5's gfx1013 is not measured. Image atomics with DIM 2D or 2D_ARRAY through a 1D T# are not measured on any GPU: they take the texel the store takes, and on any other slice leave memory unchanged and return 0, as measured for a 2D T#. Storage loads and `image_store_mip` through such a pair still throw
