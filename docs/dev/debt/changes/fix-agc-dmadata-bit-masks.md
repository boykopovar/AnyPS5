# libSceAgc

## change [sceAgcAcbDmaData, sceAgcDcbDmaData]

- [sceAgcAcbDmaData, sceAgcDcbDmaData](../../../core/libs/prx/libSceAgc/Command/src/Memory.cpp) (libSceAgc) - a console (agcbuild golden data) encoded every engine, destination, source and cache policy passed in registers: the engine keeps its low bit, the destination and source their low 4 bits, and the cache policies their low 2. The source selectors 0x14, 0x24 and 0x25 (ACB) or 0x64 (DCB) are matched before the source is masked. The arguments passed on the stack were measured on a PS5 (firmware 11.60, payload process; a title process may differ; argument types assumed) in two runs of 122 calls with no fault: the source address is written whole, low half first, the byte count keeps 26 bits and `waitForPrevious`, `writeConfirm` and `blockEngine` (DCB only; the ACB form fixes it at 0) keep bit 0. Not measured: a command buffer too small for the packet, and the effect on the GPU.
