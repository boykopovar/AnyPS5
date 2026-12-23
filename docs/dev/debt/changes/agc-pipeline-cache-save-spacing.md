# libSceAgcDriver

## add Functional

- [Periodic pipeline cache saves are spaced by the size of the last one](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineCache.cpp) (libSceAgcDriver) - each save writes the whole cache, so after one that copied more than 160 MiB the next periodic save waits one second per 16 MiB, at most 300 s, instead of 10 s. A process that ends without a teardown save in that time loses the pipelines built since the last save. The rate and the bound are chosen, not derived from a measurement of disks. `APS5_PIPELINE_CACHE_SAVE_INTERVAL_S` sets a fixed interval.
