# shader

## add Functional

- [1D gathers](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) (`image_gather4_lz` and `image_gather4_lz_o` through a 1D or 1D-array T#) take their left texel as a [hardware oracle](../HW_ORACLE.md) measured it on RDNA1 (RX 5700 XT, gfx1010) and RDNA2 (Radeon 610M, gfx1036), not on the PS5's gfx1013: u times the width is rounded to the nearest 1/256 texel exactly, half a texel is subtracted, the result is floored and the offset is added. NaN reads as 0, infinities as -64 and 64, and a coordinate of magnitude 64 or more as its remainder by 2 plus 64 of the same sign. The rounding of exact ties cannot be observed in a gather.
