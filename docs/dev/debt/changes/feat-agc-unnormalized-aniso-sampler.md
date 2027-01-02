# libSceAgcDriver

## add Functional

- [Unnormalized anisotropic S# coordinates](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestSamplerResource.cpp) (libSceAgcDriver) - A `FORCE_UNNORMALIZED` S# with an anisotropic magnification filter on a plain 1D or 2D image (explicit or implicit LOD, constant offsets) [divides the folded coordinates by the base-level size](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) and samples a normalized anisotropic sampler at LOD 0. On RDNA2 (gfx1032, not the PS5's gfx1013) the [hardware oracle](../HW_ORACLE.md) matches a four-texel row at every ratio from 1x to 16x (within about 0.01 for widths that are not powers of two), and 2D only for isotropic or magnified footprints: anisotropic minified 2D footprints differ by up to 0.5 per channel, in a way not identified. With `TRUNC_COORD` clear, a mirrored axis does not flip the implicit footprint of the anisotropic point filter. Gradients and gathers still refuse.
