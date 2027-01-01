# libSceAgcDriver

## add Functional

- [Images written after their eviction](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) (libSceAgcDriver): a storage image or color target that leaves the cache while the dispatch or draw that writes it is built is stored right after that work is recorded, each time. A store on the CPU path waits for the GPU. Labels: gpu
