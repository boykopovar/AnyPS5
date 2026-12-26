# libSceAgc

## add Silent stubs

- [sceAgcAcbAcquireMemGetSize](../../../core/libs/prx/libSceAgc/Acb/src/Memory.cpp) (libSceAgc) - returns 32, the size in bytes of the 8-dword packet `sceAgcAcbAcquireMem` writes here. A PS5 (firmware 11.60, payload process, one run) returned 32 too; the packet the console's `sceAgcAcbAcquireMem` writes, and a title process, were not measured.
