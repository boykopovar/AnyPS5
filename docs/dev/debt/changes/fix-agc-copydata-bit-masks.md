# libSceAgc

## change [sceAgcAcbCopyData, sceAgcDcbCopyData]

- [sceAgcAcbCopyData, sceAgcDcbCopyData](../../../core/libs/prx/libSceAgc/Command/src/Memory.cpp) (libSceAgc) - a console (agcbuild golden data) encoded destination and source cache policies with bits above their 2-bit fields, keeping the low 2 bits; the destination and source selectors were already encoded as the console does. The arguments passed on the stack were measured on a PS5 (firmware 11.60, payload process; a title process may differ; argument types assumed as uint8_t and uint64_t) in two runs of 100 calls with no fault: `itemSize` and `writeConfirm` keep only bit 0 (2 gives 0, 3 and 0xff give 1), and the compute form writes a 64-bit immediate with `itemSize` 0 unchanged, both dwords, without an error. Not measured: the draw form with the immediate selector (source 10) and `itemSize` 0 with an immediate above 32 bits, which still throws here; a command buffer too small for the packet; the effect on the GPU.
