# libSceHttp

## change [sceHttpDbgShowMemoryPoolStat]

- [sceHttpDbgShowMemoryPoolStat](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - a [PS5 Pro payload process on firmware 13.60](https://github.com/boykopovar/AnyPS5/pull/25335#issuecomment-7070747871) observed a no-argument diagnostic with `current` and `max` columns and no stable return value. The host export is void and prints the report to standard output. Guest pools do not back host allocations, so current use is zero. Maximum bytes are the sum of the configured sizes of live contexts, saturated at the largest 64-bit unsigned value. Without an explicit `sceHttpInit`, the linked console probe printed `efdc3ad0 ffffffff`, whereas the host implementation and its no-context test expect `00000000 00000000`. Counter meanings and firmware semantics remain unverified both before and after initialization.
