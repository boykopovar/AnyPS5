# shader

## add Functional

- [Atomics through TYPE 0/1 image T#s](../../../core/shader/recompiler/Optimization/src/ResourceMaterializer.cpp) - supersedes the atomic part of the read-only image slots entry: outside an image table they are skipped and leave memory and vdata unchanged when any bit of words 0, 1 or 3, or of word 2 below bit 31, is set; otherwise they return 0. Measured on RDNA2 (gfx1036, HIP): wave32 and wave64, DIM 2D, 13 integer atomics, their _x2 forms and fmin/fmax/fcmpswap with 32_UINT; image_atomic_add and image_atomic_cmpswap rerun through DIM 1D, also with base 0 and other words set. Image-table entries still fault; GCN guest shaders keep faulting; gfx1013 is not measured. ([ImageNullTypeAtomic](../../../core/libs/prx/libSceAgcDriver/tests/execution/ImageNullTypeAtomic.cpp))
