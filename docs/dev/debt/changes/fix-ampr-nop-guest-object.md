# libSceAmpr

## add Unknown function info

- [sceAmprCommandBufferNop, sceAmprCommandBufferNopWithData and sceAmprCommandBufferConstructNop](../../../core/libs/prx/libSceAmpr/Export.cpp) (libSceAmpr) - a command-buffer object that is NULL, unmapped, with no access or read-only raises the guest fault through `GuestFault_nid_no_patch`, as measured on firmware 11.60 in a payload process: SIGSEGV for all four kinds of object in all three functions. Not measured: an object with a valid header but an unusable `base`, unreadable `data`, `payload` or `word` pointers, a title process and the GPU side. The 0x18-byte object layout is assumed from AnyPS5, and the constructor's return value (0x28000 in the probe) is unexplained.
