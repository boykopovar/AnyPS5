# libSceAgc

## add Functional

- [sceAgcDcbGetLodStats](../../../core/libs/prx/libSceAgc/DcbDraw/src/Stats.cpp) (libSceAgc) - the packet is the console's opcode 0x8e. The [driver](../../../core/libs/prx/libSceAgcDriver/Execution/src/Pm4.cpp) validates it and skips it: no LOD statistics are collected and the buffer is never written, as with the NOP this replaced. Not measured: a null or unreadable buffer, bit 1 of the buffer address (not set separately in the probe), a command buffer too small for the packet, the effect on the GPU, and a title process (a PS5 payload process, firmware 11.60, two runs with the argument types assumed, only produced the masks the writer applies).
