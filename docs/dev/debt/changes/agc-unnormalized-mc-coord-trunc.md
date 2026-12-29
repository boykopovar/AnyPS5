# shader

## add Functional

- [MC_COORD_TRUNC](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) on proven unnormalized direct 1D/2D samples follows local RX 6650 XT gfx1032 measurements, not PS5 equivalence: round texel coordinates to 8 fractional bits, ties-even, or floor with TRUNC_COORD; bilinear MC then floors to half-texel steps. Modes 0, 1, 2, 3 and 6 are supported. Negative mirrored point indices map to exact texel centers; linear mirroring uses the quantized coordinate's absolute value. Converted filtering, min/max reduction and texel offsets throw; native MC offset/quantization ordering is unmeasured. Normalized MC is still ignored. Native evidence covers 2D procedural RGBA8, both axes, border and negative-integer cases; 1D, other formats, offsets, mip/LOD, comparison and exceptional coordinates lack native MC measurements. See PR #14964's independent MC follow-up for replay evidence. No title unblock is established.
