# libkernel

## change [sceKernelAvailableFlexibleMemorySize, sceKernelConfiguredFlexibleMemorySize, sceKernelGetPrtAperture]

- [sceKernelAvailableFlexibleMemorySize, sceKernelConfiguredFlexibleMemorySize, sceKernelGetPrtAperture](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel): A title process, read-only outputs and non-null bad outputs for available size remain unmeasured. Available size retains `SCE_KERNEL_ERROR_EFAULT` on failed non-null copyout. The [11.60 size probes](https://github.com/boykopovar/AnyPS5/pull/33313#issuecomment-8111202330) tested null for both queries but address `0x1` only for configured size. The [PRT probe](https://github.com/boykopovar/AnyPS5/pull/32966#issuecomment-8092680683) tested bad outputs only at index 0. Faults on other failed configured size and PRT writes are inferred from those runs.
