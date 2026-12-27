# libkernel

## change [sceKernelGetOperationMode]

- [sceKernelGetOperationMode](../../../core/libs/prx/libkernel/System/src/Process.cpp) (libkernel) - `(int* mode, int* submode)` comes from PPSA12544, which logs both and ignores the result. PS5 payloads (13.60 and 11.60) read mode 2 and submode 0; nothing else was written (13.60) and the result register holds no status, so it returns nothing. Known difference: on 11.60 (one run) a null or unmapped (0x1) output raised `SIGSEGV`, and with a null submode mode had already been set to -1; here null, unmapped, read-only, or partially writable outputs call `GuestFault_nid_no_patch` and leave both untouched (mode is not set to -1). Title-process values are unverified. In PPSA12544, 0x16a5889 logs both and sets a title byte if submode is 1; 0x67e404 passes its caller's arguments through; neither reads the result.
