# libSceAgcDriver

## remove [Table S#s]

## add Functional

- [Packed integer border sampling](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) - both direct S# and image-table S# paths select `VK_BORDER_COLOR_INT_OPAQUE_WHITE` for integer images without repacking converted packed integer formats (`Format2_10_10_10UInt`, `Format11_11_10UInt`), so `UnpackImageTexel` unpacks raw integer `1` into `(1, 0, 0, 0)` or `(1, 0, 0, 1)` rather than opaque white in every channel. Closes when: packed converted integer images remap opaque-white border samples before or during unpacking
