# libSceSystemService

## change [sceSystemServiceGetStatus guest output]

- [sceSystemServiceGetStatus guest output](../../../core/libs/prx/libSceSystemService/Export.cpp) (libSceSystemService) - a null or unwritable output pointer calls `GuestFault_nid_no_patch`. A PS5 (firmware 11.60, payload process; a title process may differ) answered 0 for a valid 256-byte buffer, and the call with a NULL output pointer ended in a fault signal (SIGSEGV or SIGBUS, the probe did not record which; one run). An unmapped non-null pointer is unmeasured; that it faults too is inferred from the null one, which the console does not check for.
