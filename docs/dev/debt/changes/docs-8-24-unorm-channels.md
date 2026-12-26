# libSceAgcDriver

## change [8_24_UNORM textures]

- [8_24_UNORM textures](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureFormat.cpp) (libSceAgcDriver) - multisampled textures and storage images of the packed depth-stencil formats (141 to 146) throw, as do compare samplers on 142 to 145, whose results are not measured. The PS5's gfx1013 is not measured either; sampling follows gfx1010 and gfx1036, which agree ([hardware oracle](../HW_ORACLE.md)). 141 and 142 (`8_24`) give the low 24 bits in x and the high 8 bits in y, 143 and 144 (`24_8`) the low 8 bits in x and the high 24 bits in y, both repeated in z and w. 145 (`X24_8_32_UINT`) gives the stencil byte of its second dword in all four channels, 146 (`X24_8_32_FLOAT`) the depth in its first. They are unpacked on upload, and the image of a 141 to 144 texture takes twice the guest's size. Compare samplers read only the depth of 141 and 146.
