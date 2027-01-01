# libSceAgcDriver

## add Functional

- [Images written after their eviction](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) (libSceAgcDriver): a storage image that leaves the cache while the dispatch or draw that writes it is built is stored right after that work is recorded, each time. A store on the CPU path waits for the GPU. A color target that leaves the cache between its lookup and its draw is not stored this way, and its results can be lost. Labels: gpu
