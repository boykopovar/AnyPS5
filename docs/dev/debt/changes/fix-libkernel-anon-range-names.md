# libkernel

## add Functional

- [Names of unnamed mappings](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) - `sceKernelVirtualQuery` reports memory from `sceKernelMapDirectMemory` and `sceKernelMapFlexibleMemory`, and from `sceKernelMapNamedDirectMemory`, `sceKernelMapNamedFlexibleMemory` and `sceKernelMapNamedSystemFlexibleMemory` when they refuse the name, as `anon:` and the call's return address in 12 hex digits, and as `anon` alone after `sceKernelClearVirtualRangeName`. A PS5 payload process (firmware 11.60) reported that for each of them; a title process was not measured. It also reported the first form for `mmap` (private, anonymous) and `sceKernelReserveVirtualRange`; these have no name here. Not measured, and without a name here: `sceKernelMapDirectMemory2`, batch maps and the memory pool. The console also reports `(NoName)` for some ranges it lists beside mappings, which stay empty.
