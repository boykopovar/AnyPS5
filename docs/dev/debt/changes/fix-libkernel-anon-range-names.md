# libkernel

## add Functional

- [Names of unnamed mappings](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) - `sceKernelVirtualQuery` reports memory from `sceKernelMapDirectMemory` and `sceKernelMapFlexibleMemory`, and from `sceKernelMapNamedDirectMemory` and `sceKernelMapNamedSystemFlexibleMemory` when they refuse the name, as `anon:` and the call's return address in 12 hex digits. A PS5 payload process (firmware 11.60) reported that for each of the four; a title process was not measured. It also reported that form for `mmap` (private, anonymous), `sceKernelReserveVirtualRange` and a NULL or unreadable name in `sceKernelMapNamedFlexibleMemory`, and `anon` alone for an empty name and after `sceKernelClearVirtualRangeName`; these have no name here. Not measured, and without a name here: `sceKernelMapDirectMemory2`, batch maps and the memory pool. The console also reports `(NoName)` for some ranges it lists beside mappings, which stay empty.
