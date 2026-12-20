# libSceAgcDriver

## add Functional

- [POINT_PRECLAMP, POINT_ANISO_ADJ and BLEND_ZERO_PRT](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestSamplerResource.cpp) (libSceAgcDriver) - measured on gfx1036 (RDNA2 iGPU) with `tools/hw-oracle`, not on the console's gfx1013. S# bit 92 (`MIP_POINT_PRECLAMP`) is ignored and the LOD range passes through unchanged: on gfx1036 the bit has no effect on the level read or the filter, although the [SI ISA](https://docs.amd.com/api/khub/documents/J4foK5jvufN9rTHf_DlCPw/content) describes a 0.5 added before clamping. Mip filter 3 (`POINT_ANISO_ADJ`) uses nearest selection of Vulkan's LOD, anisotropy-adjusted for an anisotropic S#; gfx1036 gives the same result as mip filter 1. Bit 94 (`BLEND_ZERO_PRT`) is ignored: guest PRT tile residency is not modelled, and the sparse images `Texture.cpp` creates leave only levels below the view's minimum LOD unbound. Gran Turismo 7 (PPSA01317, #4697) sets `MIP_POINT_PRECLAMP`.
