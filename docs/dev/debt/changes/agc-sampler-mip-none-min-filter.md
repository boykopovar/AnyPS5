# libSceAgcDriver

## add Functional

- [S# without a mip filter](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestSamplerResource.cpp) (libSceAgcDriver) - it samples the base level with the minification filter when the LOD clamped to MIN_LOD and MAX_LOD is above 0, and with the magnification filter otherwise, which the host sampler reaches with both limits clamped to 1/256. With normalized coordinates, a MIN_LOD above MAX_LOD minifies at every LOD; an unnormalized S# has its own entry. Measured with the [hardware oracle](../HW_ORACLE.md) on RDNA2 (gfx1036), not on the console's gfx1013.
