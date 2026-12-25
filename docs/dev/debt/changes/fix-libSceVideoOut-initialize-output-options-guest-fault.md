# libSceVideoOut

## change [sceVideoOutInitializeOutputOptions guest output]

- [sceVideoOutInitializeOutputOptions guest output](../../../core/libs/prx/libSceVideoOut/src/Output.cpp) (libSceVideoOut) - an unwritable non-null options pointer calls `GuestFault_nid_no_patch`, as a PS5 payload process (firmware 11.60) took SIGSEGV in the call for a `PROT_NONE` page; a title process was not measured. A null options pointer still returns `0x80290002`, and a writable one receives 64 bytes with the first word `0x00FF0000`.
