# shader

## change [Image format 131]

- [Image format 131](../../../core/shader/recompiler/Optimization/src/ResourceMaterializer.cpp) (shader recompiler) - T# FORMAT 131 (`Format6E4Float`) throws for a write, packed MIMG access, atomic, LOD query and DCC fast-clear codes 0001, 1110 and 1111; samples and gathers have the limits of the converted unorm images. No Vulkan format has its layout, so the shader decodes an `R32_UINT` image: R, G and B are bits 0-9, 10-19 and 20-29, each an unsigned float with a 4-bit exponent (bias 7) over a 6-bit mantissa, denormal at exponent 0 and finite at 15; A is bits 30-31 as UNORM, the nearest f32 (or f16 with D16) of alpha/3. Loads are measured on gfx1036, samples and gathers on gfx1010 and gfx1036 ([hardware oracle](../HW_ORACLE.md)), not on gfx1013: point samples and gathers matched exactly and bilinear samples, blended from decoded texels with 8-bit weights, within 6e-8 of the largest texel.
