# libc

## change [Application heap without process parameters]

- [Application heap without process parameters](../../../core/libs/prx/libc/src/ApplicationProcessParameters.cpp) (libc) - an executable relinked from an ELF without a `PT_SCE_PROCPARAM` segment, such as a ps5-payload-dev SDK program, records that it has no parameters: an empty `.procpar` section on Windows, an empty `PT_SCE_PROCPARAM` header on Linux and macOS. The heap then registers its default allocator and `sceKernelGetProcParam` returns a zeroed 0x40-byte block, so the callers that read the compiled SDK version at offset 16 see 0. On the console such a program runs inside its launcher's process, whose parameters and allocator are not modelled. On Linux and macOS the output of an older relinker has no such header and still stops with `invalid or missing process parameters` until it is relinked
