# libkernel

## add Functional

- [sceKernelMapNamedDirectMemory, sceKernelMapNamedFlexibleMemory](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) - a name of 32 or more bytes returns `ENAMETOOLONG`, a NULL or unreadable one `EFAULT`, both with `errno` set; the memory stays mapped and is named after the caller, as an unnamed mapping is. An empty name is reported as `anon`. A PS5 payload process (firmware 11.60, 2026-12-27) gave these answers for both functions with 32 bytes, NULL, the unmapped address 0x10 and an empty name, and named a mapping with 31 characters (`sceKernelMapNamedDirectMemory`, 2026-11-07); a title process was not measured, longer names follow from the 32-byte case. `sceKernelMapNamedSystemFlexibleMemory` sets the same `errno` for 32 bytes and NULL, as measured there; an unreadable name throws and an empty one stays empty, both unmeasured.
