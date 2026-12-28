# libkernel

## change [sceKernelGetOperationMode]

- [sceKernelGetOperationMode](../../../core/libs/prx/libkernel/System/src/Process.cpp) (libkernel) - `(int* mode, int* submode)` comes from PPSA12544, which logs both and ignores the result. PS5 payloads (13.60 and 11.60) read mode 2 and submode 0; nothing else was written (13.60), the result register holds no status (returns nothing), and `errno` stayed unchanged (11.60). On 11.60, null or `0x1` mode left submode untouched and faulted (`SIGSEGV`), while null or `0x1` submode set mode to -1 and faulted (two runs, starts `0xaaaaaaaa`/`0x55555555`); here null, unmapped, read-only, and page-straddling outputs call `GuestFault_nid_no_patch` the same way (read-only and straddling are unmeasured). Title-process values are unverified. In PPSA12544, 0x16a5889 logs both and sets a title byte if submode is 1; 0x67e404 passes caller arguments through; neither reads the result.
