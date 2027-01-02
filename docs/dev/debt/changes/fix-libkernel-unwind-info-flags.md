# libkernel

## change reports the mapped image path as the name

- [sceKernelGetModuleInfoForUnwind](../../../core/libs/prx/libkernel/Module/src/Module.cpp) (libkernel) - reports the mapped image path as the name, where firmware 13.60's `libkernel.sprx` (@ 0x36300) copies the name `sys_dynlib_get_info_ex` returns with option 2 and a payload process got an empty name for libkernel and libSceLibcInternal. `flags` 1 answers for every address of a loaded image; on PS5 firmware 11.60 it answered only in segment 0 of the two system modules measured and returned `ESRCH` in their other three segments. `flags` 2 answers in a writable, non-executable segment, as measured there for segment 3 (protection 3); whether the console selects it by protection or by position, addresses between segments and other segment layouts are not measured. Images that are not guest modules (host libraries) follow the same rules, which has no console counterpart
