# libkernel

## change [Alignment of a fixed mapping]

- [Alignment of a fixed mapping](../../../core/libs/prx/libkernel/DirectMemory/DirectMemory.cpp) (libkernel) - with `MAP_FIXED`, the direct, flexible, anonymous and file-backed maps, `sceKernelReserveVirtualRange` and `sceKernelMemoryPoolReserve` require the address to be page-aligned only; the alignment argument is still checked for being a power of two no smaller than a page, but places nothing. [FreeBSD 11.4's `vm_mmap`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/vm/vm_mmap.c) applies `MAP_ALIGNED` only when it searches for an address, and [shadPS4's `MapMemory`](https://github.com/shadps4-emu/shadPS4/blob/a808e7626e3c7de8d0f0fda6a91f620b42f6c762/src/core/memory.cpp) aligns only a mapping without `Fixed`; a PS4 title (CUSA01709) maps direct memory at a fixed address aligned to 0x8000 with an alignment of 0x200000. Not measured on a console. Closes when: measured on a PS5
