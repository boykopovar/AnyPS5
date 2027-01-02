# libSceGnmDriver

## add Silent stubs

- [sceGnmDrawIndexMultiInstanced](../../../core/libs/prx/libSceGnmDriver/Export.Draw.cpp) (libSceGnmDriver) - where `sceKernelIsNeoMode` returns 0 it returns 0 after writing only a NOP packet, so nothing is drawn. A firmware 13.60 console did this in a process whose library printed base mode ([#31894](https://github.com/boykopovar/AnyPS5/issues/31894)); base mode itself is not proven.

## add Unknown function info

- [Opaque and multi-instanced draws](../../../core/libs/prx/libSceGnmDriver/Export.Draw.cpp) (libSceGnmDriver) - which mode check the console follows is not measured: the measured process printed base mode while `sceKernelIsNeoMode` returned 1 ([#31894](https://github.com/boykopovar/AnyPS5/issues/31894)). AGC rejects the opaque draw's initiator 0x42 on submission, in both modes. Outside Neo mode, misaligned addresses, flag bits above bit 0 and unwritable buffers were not measured: the first two throw, the last returns -1. Only index count 0x33 and instance count 0x44 were run.
