# libkernel

## add Unknown function info

- [Committed pool pages and their reservation](../../../core/libs/prx/libkernel/DirectMemory/DirectMemory.cpp) (libkernel) - pages committed by `sceKernelMemoryPoolCommit`, whatever their protection, leave the reservation until `sceKernelMemoryPoolDecommit` returns them to it; a decommit leaves other pages, mapped or reserved, as they are. A protect granting any access to reserved pages also takes them out of it for good; the console's behaviour there is not measured. `sceKernelVirtualQuery` reports committed pool pages as pooled and committed and not flexible, as KytyPS5 does, also unmeasured; reserved pool pages are reported as a plain reservation. Closes when: measured on a PS5
