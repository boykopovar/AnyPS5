# libSceAgcDriver

## add Functional

- [Sampled textures with a base level](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver) - a sampled 2D or 2D array snapshot is allocated and uploaded from its T#'s base level on, since its view cannot reach the levels above it (`APS5_NO_BASE_LEVEL_TRIM=1` keeps the whole chain). sRGB-expanded, cleared, depth-compare and repacked-format textures, cube, 3D and 1D textures, and snapshots of only the levels from a minimum LOD on still allocate every level, and a trimmed texture still reads and watches the guest bytes of the levels it leaves out, so a CPU store into them still replaces it. Closes when: those textures are allocated from their base level too, and a texture reads and watches only the levels it uploads.
