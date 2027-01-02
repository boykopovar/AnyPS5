# libSceAgcDriver

## add Functional

- [Sampled textures with a base level](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver) - a sampled snapshot uploaded from guest memory is allocated from its T#'s base level to its last level, since its view cannot reach the others (`APS5_NO_BASE_LEVEL_TRIM=1` keeps the levels above the base level of a 2D or 2D array snapshot that is not sRGB-expanded, cleared, depth-compare, repacked-format or a snapshot of only the levels from a minimum LOD on). A trimmed texture still reads and watches the guest bytes of the levels it leaves out, so a CPU store into them still replaces it. Closes when: a texture reads and watches only the levels it uploads.
