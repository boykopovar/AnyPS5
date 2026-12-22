# libSceAgcDriver

## add Functional

- [memory type report](../../../core/libs/prx/libSceAgcDriver/Execution/src/MemoryTypes.cpp) (libSceAgcDriver) - `APS5_TRACE_MEMTYPE` counts a CPU write only where the driver collects the range from the write watch, not for ranges the watch only assumes were stored (a private mapping, a range watched again). The first collect of a direct-memory page counts as a CPU write even without a CPU store, inflating `cpu wrote`, `both` and `cpu after gpu`. A CPU write is ordered when collected: a store before `MarkWritten` on an already collected page, collected after it, counts as CPU after GPU. A GPU write counts only for changed driver stores, `MarkWritten` and pending storage image layers. Writes are kept per 4 KiB guest page, not per alias. The type is read when the line is printed: a retyped range counts under its new type, an unmapped or released one outside direct memory. Windows only.
