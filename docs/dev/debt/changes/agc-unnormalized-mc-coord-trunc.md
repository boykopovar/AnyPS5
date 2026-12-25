# libSceAgcDriver

## change [TRUNC_COORD]

- [TRUNC_COORD](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestSamplerResource.cpp) (libSceAgcDriver) is still ignored outside the MC_COORD_TRUNC shader path; point selection and bilinear weights follow the host sampler. Native RDNA2 (RX 6700 XT) rounds scaled coordinates to 8 fractional bits, ties-even, for 0 and truncates for 1. AMD Windows driver 32.0.21045.5002 truncates for nearest and rounds for linear: a TRUNC_COORD 0 point sample within 1/512 texel below an edge can read below it where native reads above; normalized k/width computed in f32 often lands there. A TRUNC_COORD 1 bilinear weight can be 1/256 above native. Gfx1036 driver 31.0.22044.1 instead rounds the near-edge nearest case for 0 and truncates for 1, so a workaround tuned to the other driver is wrong there. Other host drivers remain unmeasured.

# shader

## add Functional

- [MC_COORD_TRUNC](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) on proven unnormalized direct 1D/2D samples follows local RX 6650 XT gfx1032 measurements, not PS5 equivalence: round texel coordinates to 8 fractional bits, ties-even, or floor with TRUNC_COORD; bilinear MC then floors to half-texel steps. Modes 0, 1, 2, 3 and 6 are supported. Negative mirrored point indices map to exact texel centers; linear mirroring uses the quantized coordinate's absolute value. Converted filtering, min/max reduction and texel offsets throw; native MC offset/quantization ordering is unmeasured. Normalized MC is still ignored. Native evidence covers 2D procedural RGBA8, both axes, border and negative-integer cases; 1D, other formats, offsets, mip/LOD, comparison and exceptional coordinates lack native MC measurements. See PR #14964's independent MC follow-up for replay evidence. No title unblock is established.
