# libSceAgc

## add Silent stubs

- [sceAgcAcbDispatchIndirectGetSize](../../../core/libs/prx/libSceAgc/Acb/src/Dispatch.cpp) (libSceAgc) - returns 16, the size in bytes of the 4-dword packet `sceAgcAcbDispatchIndirect` writes here. A PS5 (firmware 11.60, payload process, one run) returned 16 too; the packet the console's `sceAgcAcbDispatchIndirect` writes, and a title process, were not measured.
