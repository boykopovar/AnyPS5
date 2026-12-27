# libSceGnmDriver

## add Unknown function info

- [Opaque and multi-instanced draws](../../../core/libs/prx/libSceGnmDriver/Export.Draw.cpp) (libSceGnmDriver) - in Neo mode they write the Neo provider's packets. Outside it they follow a firmware 13.60 payload process whose library printed base mode while `sceKernelIsNeoMode` returned 1 ([#31894](https://github.com/boykopovar/AnyPS5/issues/31894)), so which check the console follows is not measured. There, misaligned addresses, flag bits above bit 0 and unwritable buffers were not measured: the first two throw, the last returns -1; only index count 0x33 and instance count 0x44 were run.
