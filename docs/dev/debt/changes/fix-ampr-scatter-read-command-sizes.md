# libSceAmpr

## add Unknown function info

- [sceAmprMeasureCommandSizeReadFileGather](../../../core/libs/prx/libSceAmpr/Export.cpp) (libSceAmpr) - returns 12 for every valid offset, the size of the record `sceAmprAprCommandBufferReadFileGather` writes here. Firmware 11.60 (payload process, 2 runs) returned 8 up to offset 0x3ffff and 12 from 0x40000, and recorded as many bytes. It also refused a length of exactly 4 GiB with `SCE_KERNEL_ERROR_EINVAL`, which is accepted here. The scatter and gather-scatter records have the sizes measured there but use an AnyPS5 encoding
