# libSceRandom

## change [sceRandomGetRandomNumber]

- [sceRandomGetRandomNumber](../../../core/libs/prx/libSceRandom/Export.cpp) (libSceRandom) - in a PS5 payload process on firmware 13.40, a null buffer with size 0 returned `SCE_RANDOM_ERROR_INVALID` (0x817C0016). A writable buffer returned success with sizes 0 and 1, and the zero-size call left its byte unchanged. On firmware 11.60 (payload process, two runs; a title process may differ) the sizes 8 and 64 succeeded and wrote exactly that many bytes, the sizes 65, 128 and 129 returned 0x817C0016 and wrote nothing, a null buffer returned 0x817C0016 for the sizes 0 and 8, a buffer at 0x10 with size 0 returned success, and a buffer at 0x10 with size 8 raised SIGSEGV. AnyPS5 matches all of these except the last, where it returns 0x817C0016 as a host-safety fallback instead of faulting. The prototype is assumed; read-only and PROT_NONE buffers were not measured, as the run ended at that fault.
