# libSceAmpr

## add Unknown function info

- [sceAmprMeasureCommandSizeReadFileGather](../../../core/libs/prx/libSceAmpr/Export.cpp) (libSceAmpr) - returns 12 for every valid offset, the size of the record `sceAmprAprCommandBufferReadFileGather` writes here. Firmware 11.60 (payload process, 2 runs) returned 8 at offset 0 and 12 at 4 GiB, both for 0x1000 bytes; where it changes between the two is not measured, and 8 bytes cannot hold an opcode, a 32-bit size and a 32-bit offset together. `sceAmprMeasureCommandSizeReadFileScatter` returned 12, and `sceAmprMeasureCommandSizeReadFileGatherScatter` 16 at offset 0 and 20 at 4 GiB, as here; the switch exactly at 4 GiB is chosen, not measured, after `sceAmprMeasureCommandSizeReadFile`, which returned 20 at 0xffffffff and 24 at 4 GiB. The records use an AnyPS5 encoding of the measured size; the console's bytes are not known.
