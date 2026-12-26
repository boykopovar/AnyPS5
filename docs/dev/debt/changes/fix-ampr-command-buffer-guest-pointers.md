# libSceAmpr

## add Unknown function info

- [APR and AMM command-buffer recorders](../../../core/libs/prx/libSceAmpr/Export.cpp) (libSceAmpr) - console fault delivery, partial writes and read-only object error precedence are unmeasured for `sceAmprAprCommandBufferMapEnd`, `sceAmprAprCommandBufferReadFileGather`, `sceAmprAprCommandBufferResetGatherScatterState`, `sceAmprAmmCommandBufferUnmap`, `sceAmprAmmCommandBufferRemapIntoPrt` and `sceAmprAmmCommandBufferUnmapToPrt`. Each reads the 0x18-byte `CommandBufferObject` through `GuestCopyIn_nid_no_patch` and checks writability with `GuestWritable_nid_no_patch` before mutating or expanding it, raising `GuestFault_nid_no_patch` when inaccessible or unwritable on an appending call while preserving `errno`. Null pointers still return `SCE_KERNEL_ERROR_EINVAL`, and readable objects rejected before appending still return their existing error.
