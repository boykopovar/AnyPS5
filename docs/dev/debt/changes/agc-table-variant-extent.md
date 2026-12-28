# libSceAgcDriver

## change dynamic-resolution variant of another entry

- An [image table](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) entry whose T# is a dynamic-resolution variant of another entry (same address, format, tiling and mips, other width or height) borrows that entry's texture: the one the newest storage write used, else the active depth surface, else the largest accessible by guest bytes, then by extent. `image_get_resinfo` and the bounds of texel fetches use the extent in the entry's own T#. Its texels, normalized coordinates and `image_get_lod` still use the borrowed texture, where the console reads the memory in the layout of the entry's own T#. A remembered table is reused only while the same entries would be chosen again. A cached set repeats the choice on its full walk but not on its fast proof: a write over the surface fails that proof anyway, a depth surface made active over it without a write does not.
