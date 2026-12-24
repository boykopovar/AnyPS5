# libkernel

## add Unknown function info

- [Committed pool pages and their reservation](../../../core/libs/prx/libkernel/DirectMemory/DirectMemory.cpp) (libkernel) - pages committed by `sceKernelMemoryPoolCommit`, whatever their protection, leave the reservation until `sceKernelMemoryPoolDecommit` returns them to it; a decommit leaves other pages, mapped or reserved, as they are. The query does not split a reservation at protected pages, as [a PS4 does](https://github.com/ps4emulation/integration_tests/blob/2c4f767bcb/tests/code/memory_test/code/test_100.cpp#L3663-L3682). `sceKernelVirtualQuery` reports committed pool pages as pooled and committed and not flexible, as KytyPS5 does, also unmeasured; reserved pool pages are reported as a plain reservation. `sceKernelMemoryPoolGetBlockStats` counts the same record, so pages unmapped while committed are free blocks again, also unmeasured. Closes when: measured on a PS5
