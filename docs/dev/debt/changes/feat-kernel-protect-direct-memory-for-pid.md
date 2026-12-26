# libkernel

## change [sceKernelProtectDirectMemoryForPID]

- [sceKernelProtectDirectMemoryForPID](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) - only the guest's own pid can take a range, since it runs as the only process: any other pid returns 0x80020003 with `errno` 3, where a console grants the range to that process. A payload process on firmware 14.42 measured the rest: pid 0 returns 0x80020016 without setting `errno`, a pid that does not exist 0x80020003, an unaligned offset or a range that is not allocated 0x80020016 with `errno` 22, and length 0 returns 0. The protection becomes the most a later map of the range may ask for, `sceKernelMapDirectMemory` above it returning 0x8002000D, while existing mappings keep theirs; releasing the range clears it. Not measured: GPU bits in the limit or the map, whether the other direct map calls honour it (they do here) and whether `sceKernelMprotect` does (it does not here), and which check wins when several fail
