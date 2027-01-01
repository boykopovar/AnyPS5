# libSceAmpr

## add Unknown function info

- [sceAmprAprCommandBufferReadFileGather](../../../core/libs/prx/libSceAmpr/Export.cpp) (libSceAmpr) - records a length of exactly 4 GiB, which is not measured. On firmware 11.60 (payload process, 2 runs) `sceAmprMeasureCommandSizeReadFileGather` refused 4 GiB with `SCE_KERNEL_ERROR_EINVAL`, as here, while `sceAmprMeasureCommandSizeReadFileScatter` and `sceAmprMeasureCommandSizeReadFileGatherScatter` accepted it. The gather and scatter records have the sizes measured there but use an AnyPS5 encoding. Closes when: the recording call is measured with 4 GiB on a PS5
