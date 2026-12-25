# libSceAgcDriver

## change [Sampler parameter bounds and validation]

- [Sampler parameter bounds and validation](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestSamplerResource.cpp) (libSceAgcDriver) - a MIN_LOD above MAX_LOD and the MAX_ANISO_RATIO values 5 to 7 follow the [hardware oracle](../HW_ORACLE.md) on RDNA2 (gfx1036); the console's gfx1013 is not measured. The LOD is clamped to MAX_LOD first and to MIN_LOD last, so an inverted range holds it at MIN_LOD, and ratios 5 to 7 filter as 1x. Measured in wave32 with MIP_FILTER 0 to 2; multisampled views do not filter and wave64 is not measured. An unnormalized sampler with a mip filter and an inverted range throws, because its host sampler always reads LOD 0 with the magnification filter. LOD bias, border colors and mirror clamps are still checked against host limits, and what the hardware does with the other out-of-range fields is not measured.
