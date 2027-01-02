# shader

## add Functional

- [Gathers of 32_UINT and 32_SINT depth planes](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) read a float image, so on NVIDIA (GeForce RTX 5070 Ti, driver 621.47) `image_gather4_lz` returns a zero of its sign for a texel whose bits are a denormal float (0x00000005 as 0, 0x80000001 as 0x80000000) and 0x7fffffff for one whose bits are a NaN (0xffffffff). `image_load` returns the texel unchanged there, and both do on RDNA2 (Ryzen 5 7600X, driver 31.0.22044.1). A gather built from single loads, as the one with an explicit level is, might avoid it; not tried.
