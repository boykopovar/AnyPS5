# libSceAgc

## add Functional

- [sceAgcCbReleaseMem](../../../core/libs/prx/libSceAgc/Cb/src/Sync.cpp) (libSceAgc) - the console writer kept bit 2 of a selector-2 address (`0x200014284` stayed `0x200014284`) and of a selector-3 address (`0x11223344556f` became `0x11223344556c`, firmware 14.40); this writer clears it, because the [driver](../../../core/libs/prx/libSceAgcDriver/Execution/src/Pm4.cpp) rejects a 64-bit release at an address that is not 8-byte aligned, and whether the console executes such a release is not measured. Not measured: `sceAgcQueueEndOfPipeActionPatchAddress` on such a packet, the effect on the GPU, and a title process (a PS5 payload process, firmware 11.60, two runs with the argument types assumed, only produced the masks and zeroed fields the writer applies).
