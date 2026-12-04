# libSceAgcDriver

## add Functional

- [Tiled storage at release labels](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver) publishes pending tiled storage images with partial 64 KiB edge blocks before a `RELEASE_MEM` label within the existing 1 MiB readback limit. The limit is a driver policy. A CPU store before the label can still leave the rest of the same block unpublished. Write watching cannot identify the written bytes or distinguish a later store from reuse of that memory in the same mapping. See [#865](https://github.com/boykopovar/AnyPS5/issues/865).
