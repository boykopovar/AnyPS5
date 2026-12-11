# shader

## add Functional

- [Packed horizontal gather with clamp-to-border Y](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) on gfx1010 (RX 5700 XT, Windows 32.0.21045.29003) returned four zero words from a 2D RGBA8_UNORM image when all four columns were in bounds, the normalized Y coordinate was below 0 or at least 1 and sampler CLAMP_Y was 6. This held for transparent black, opaque black and opaque white border colors. With CLAMP_Y 0–5 or 7 and transparent black, the same instruction returned the first row below 0 and the last row at or above 1. Changing the padding fill from 0 to 0xee left every result unchanged. Windows that cross an X edge were not measured. The current translation returns the first row for negative Y in mode 6 and zeros above the image in the other modes. The PS5's gfx1013 is unmeasured.
