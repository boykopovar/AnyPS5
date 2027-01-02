# libkernel_sys

## change [sceKernelGetProcessType]

- [sceKernelGetProcessType](../../../core/libs/prx/libkernel_sys/Export.cpp) (libkernel_sys) - measured in a PS5 payload process (firmware 11.60, 2026-11-06 22:10 UTC): the own pid and -1 return 2, as in the payload process, pids 0 and 1 return `0x80020002`, and other unknown pids `0x80020003`; a title process was not measured
