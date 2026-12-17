# libkernel

## change [sceKernelAllocateDirectMemoryForApp]

- [sceKernelAllocateDirectMemoryForApp](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) - the answer of a title process and the reason for the ENOENT below are not measured. It forwards to `sceKernelAllocateDirectMemory`, assumed from the shared six-argument signature that the same title's pinned [`native/pw_dmem_share.h`](https://github.com/mihawk-99/PS5_MihawkOS/blob/8a9c117cb265d0f54ead53b0aa37cdc8c0dc9c91/native/pw_dmem_share.h#L17) declares. A payload process on firmware 11.60 (two runs; `sceKernelGetDirectMemorySize` read 0, so the end offset was INT64_MAX) got `0x80020002` (ENOENT) from it for a 2 MiB request with 2 MiB alignment, for length 0 and for alignment 3, while the plain call returned 0 for the first and `0x80020016` (EINVAL) for the other two. Here both calls answer alike.
