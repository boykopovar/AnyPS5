# libSceAgcDriver

## add Functional

- [Storage image evictions](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver): a linear image, or one of at most 64 KiB, that the storage cache evicts with results pending over write-watched memory is stored like an idle one, so the eviction waits for the GPU. Outside the write watch, and for tiled blocks no unit shadow could be made for, the GPU still copies the results when the batch runs, and guest writes made before that are overwritten.
