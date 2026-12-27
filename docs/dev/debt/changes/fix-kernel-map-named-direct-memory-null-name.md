# libkernel

## add Functional

- [sceKernelMapNamedDirectMemory](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) - a name of 32 or more bytes returns `ENAMETOOLONG` and a NULL name returns `EFAULT`; the memory stays mapped and is named after the caller, as an unnamed mapping is. A PS5 payload process (firmware 11.60) measured 31 characters (named), 32 characters and NULL on 2026-11-07; a title process was not measured, longer names follow from the 32-character case. On 2026-12-27 it reported `anon` for an empty name, which stays empty here, and returned `EFAULT` for an unreadable name, where this returns 0. `sceKernelMapNamedFlexibleMemory` gave the same errors there, with the memory mapped; here it returns 0 and cuts a longer name to 31 characters.
