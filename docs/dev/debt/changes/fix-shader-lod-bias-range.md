# libSceAgcDriver

## change [S# LOD bias]

- [S# LOD bias](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Sampler.cpp) (libSceAgcDriver) beyond 15 is applied in the shader, not the host sampler, because Vulkan limits `mipLodBias` and the sum of sampler and shader bias to `maxSamplerLodBias`. A shader bias saturates to -16 to 16 - 1/256 before the S# bias is added in full; an explicit LOD (0 for `_lz`) takes the S# bias without saturating; a NaN bias or LOD counts as 0. Measured with the [hardware oracle](../HW_ORACLE.md) on RDNA1 (gfx1010) and RDNA2 (gfx1036), not on gfx1013. A sampler table entry beyond 15, a cube image, an LOD query or an adjusted sample with such a bias throws, as does a bias of 15 or less above the device's `maxSamplerLodBias`. With an S# bias of 15 or less the host adds the two, so a sum past `maxSamplerLodBias` is clamped where the console's is not.
