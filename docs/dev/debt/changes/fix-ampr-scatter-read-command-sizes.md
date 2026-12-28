# libSceAmpr

## add Unknown function info

- [sceAmprMeasureCommandSizeReadFileGather](../../../core/libs/prx/libSceAmpr/Export.cpp) (libSceAmpr) - accepts a length of exactly 4 GiB, as `sceAmprAprCommandBufferReadFileGather` does, where firmware 11.60 (payload process, 2 runs) returned `SCE_KERNEL_ERROR_EINVAL` at each of 79 offsets and still accepted 4 GiB - 1. `sceAmprMeasureCommandSizeReadFileScatter` and `sceAmprMeasureCommandSizeReadFileGatherScatter` accepted 4 GiB there, as here. What the recording call does with 4 GiB is not measured. The gather and scatter records have the sizes measured there but use an AnyPS5 encoding
