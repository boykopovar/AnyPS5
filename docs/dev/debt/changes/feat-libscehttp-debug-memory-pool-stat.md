# libSceHttp

## change [sceHttpDbgShowMemoryPoolStat]

- [sceHttpDbgShowMemoryPoolStat](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - a [PS5 Pro payload process on firmware 13.60](https://github.com/boykopovar/AnyPS5/pull/25335#issuecomment-7070747871) observed a no-argument diagnostic with `current` and `max` columns and no stable return value. The host export is void and prints the report to standard output. Guest pools do not back host allocations, so current use is zero. Maximum bytes are the sum of the configured sizes of live contexts, saturated at the largest 64-bit unsigned value. Firmware counter semantics after initialization remain unverified.
