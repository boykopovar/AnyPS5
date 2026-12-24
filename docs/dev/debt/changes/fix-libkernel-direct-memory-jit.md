# libkernel

## add Functional

- [Range names after a fixed map](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) - a fixed flexible, direct, system flexible or `mmap` map and a fixed reservation drop the range names of the pages they replace, as `sceKernelMunmap` does. On a console only a map after `sceKernelMunmap` was measured ([#17012](https://github.com/boykopovar/AnyPS5/pull/17012)); a map placed directly over a named range was not. AMM fixed maps and fixed memory pool reservations drop them too; a memory pool commit does not. Closes when: a fixed map over a named range is measured on a PS5
