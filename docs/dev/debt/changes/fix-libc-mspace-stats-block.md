# libc

## add Unknown function info

- [sceLibcMspaceMallocStats and sceLibcMspaceMallocStatsFast](../../../core/libs/prx/libc/src/Mspace.cpp) (libc) - measured on a PS5 (firmware 11.60), both alike: only a block of size 0x28 and version 1 is filled (0, bytes 8 to 39); any other measured size or version returns 1 and leaves the block alone, a null block returns 0, a block at 0x10 or a heap at 0 or 0x10 faults. Differences: a fresh 256 KiB mspace counts 1440 bytes in use, 1000 allocated bytes count 1024 and 20000 count 20032, where ours starts at 0 and counts the rounded request; the console's `SCE_LIBC_INIT_MALLOC_MANAGED_SIZE` hint is not printed. Not measured: a readable address that is no mspace, which still returns 22, and a bad heap together with a null block, where the heap is checked first. `sceNpHeapGetStat` (libSceNpCommon) returning 22 for a heap without an mspace is chosen, not measured.
