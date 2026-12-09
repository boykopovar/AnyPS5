# libSceAgcDriver

## add Functional

- [Storage-image copies of sampled textures](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver) - sampled snapshots uploaded from guest memory omit levels after LAST_LEVEL. Storage-image copies (depth, block, repacked and sRGB-expanded copies) still allocate every level and view from BASE_LEVEL because their refresh copies the storage image level by level. Views of the storage image itself share its full chain.
