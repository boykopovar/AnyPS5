# libSceAgcDriver

## add Functional

- [First write of a large tiled image before a label](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver): a tiled image over 1 MiB and up to 64 MiB is stored before a label only for the first write of its host image. A CPU read after a label behind any later write, or of a larger image, still sees stale bytes until something else stores the image. The store is made whether or not the CPU reads the image. The 64 MiB limit covers a 3840x2160 target of 8 bytes per texel and is a driver policy, not measured console behaviour.
