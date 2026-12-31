# libSceAgcDriver

## add Functional

- [Pipeline cache files of 4 GiB or more](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineCache.cpp) (libSceAgcDriver) - on AMD GPUs on Windows a pipeline cache file of 4 GiB or more is dropped and rebuilt from empty, since the driver was seen returning no more data than that and later pipelines were never saved. Every pipeline in it is compiled again once. Closes when: the oldest entries can be evicted instead.
