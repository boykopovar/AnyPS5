# libSceAgcDriver

## add Functional

- [memory type report](../../../core/libs/prx/libSceAgcDriver/Execution/src/MemoryTypes.cpp) (libSceAgcDriver) - `APS5_TRACE_MEMTYPE` counts a CPU write only where the driver collects the range from the write watch, not for ranges the watch only assumes were stored (private or rewatched). The first collect of a direct-memory page counts as a CPU write even without a CPU store, inflating `cpu wrote`, `both` and `cpu after gpu`. A CPU write is ordered when collected: a store before `MarkWritten` on an already collected page, collected after it, counts as CPU after GPU. GPU writes are changed driver stores, pending storage image layers and `Mark*Written` ranges; the last are what may be written, so `gpu wrote` is an upper bound. Writes are kept per 4 KiB guest page, not per alias. The type is read at print time: a retyped range counts under the new type, an unmapped or released one outside direct memory. Windows only.
