# libSceAgcDriver

## change [8_24_UNORM textures]

- [8_24_UNORM textures](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureFormat.cpp) (libSceAgcDriver) - guest format 141 (`8_24_UNORM` in the [AMD GFX10 IMG_FMT table](https://github.com/GPUOpen-Drivers/pal/blob/c5e800072a32f68b6ccc4422936d96167c6e0728/src/core/hw/gfxip/gfx9/chip/gfx9_plus_merged_enum.h)) is unpacked to `R32G32_SFLOAT`, the low 24 bits in x and the high 8 bits in y, both repeated in z and w, as RDNA1 and RDNA2 return them (gfx1010 and gfx1036, [hardware oracle](../HW_ORACLE.md)); the unpacked image takes twice the guest's size. Compare samplers read the depth alone, through `D24_UNORM_S8_UINT` or a `D32_SFLOAT` conversion. Multisampled 141 textures throw. 142 and 145 have no `D24_UINT`/`D32_UINT`, 143/144 pack stencil first and 146 needs a repack into `D32_SFLOAT_S8_UINT`, so they throw, as do storage images of 141. The PS5's gfx1013 is not measured.
