# libSceSystemService

## add Functional

- [sceSystemServiceLoadExec argument list](../../../core/libs/prx/libSceSystemService/Export.cpp) (libSceSystemService) - returning `SYSTEM_SERVICE_ERROR_PARAMETER` for an unreadable argument list or argument string is a host-safety fallback; whether the console faults or returns an argument error is unmeasured. Each argument is copied with a 65536-byte host limit, which is not a console measurement. `sceLncUtilLoadExec` forwards the same list and therefore returns the SystemService parameter error for that input.
