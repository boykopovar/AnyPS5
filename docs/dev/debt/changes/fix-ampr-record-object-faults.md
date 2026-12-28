# libSceAmpr

## add Functional

- [AMPR marker, scatter-read, wait, write and map-begin recorders](../../../core/libs/prx/libSceAmpr/Export.cpp) (libSceAmpr) - a null command-buffer object still returns `SCE_KERNEL_ERROR_EINVAL`, where firmware 11.60 (payload process, two runs, all 25 functions) raised SIGSEGV. As measured there, an object that cannot be read raises the guest fault, one without a buffer returns `SCE_KERNEL_ERROR_EPERM`, also when it is read-only, and a read-only object with a buffer faults. `sceAmprAprCommandBufferMapBegin` and `sceAmprAprCommandBufferMapDirectBegin` report the first two before invalid arguments. The console rejected all 756 argument combinations tried for each (3 addresses, 18 protections, 7 types, 2 sizes) with `EINVAL`; AnyPS5 accepts many of them, the reason is not known, and the fault of a read-only object with accepted arguments is assumed. The order against invalid arguments is not measured for the other functions, nor is a title process
