# libSceAgcDriver

## add Functional

- [POINT_PRECLAMP, POINT_ANISO_ADJ and BLEND_ZERO_PRT](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestSamplerResource.cpp) (libSceAgcDriver) - not measured on the console or an RDNA part. With S# bit 92 (`MIP_POINT_PRECLAMP`) and a point mip filter, the hardware adds 0.5 to the LOD before clamping it ([SI ISA](https://docs.amd.com/api/khub/documents/J4foK5jvufN9rTHf_DlCPw/content)), so a clamped LOD selects the truncated bound; the host sampler gets the LOD range truncated to whole levels, which differs only for a LOD halfway between levels (Vulkan rounds down). A minimum LOD in (0, 1) with different magnification and minification filters, and preclamping with mip filter 3, throw. Mip filter 3 (`POINT_ANISO_ADJ`) uses nearest selection of Vulkan's LOD, anisotropy-adjusted for an anisotropic S#. Bit 94 (`BLEND_ZERO_PRT`) is ignored: no image is sparse-resident. Gran Turismo 7 (PPSA01317, #4697) sets `MIP_POINT_PRECLAMP`.
